// damage.c — see damage.h for the model this implements.
#include "damage.h"

#include "engine/core.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ── where a hit's time actually goes (build with -DHF_PROFILE) ───────────────
//
// The number this exists to split is `one hit` from --bench, because that
// number is quoted as if it were a property of the design. It is not: most of
// it is the software rasteriser filling the artwork render target, and on the
// GPU the game actually ships on that work is close to free. Separating the
// fills from the bookkeeping is the difference between "the destruction model
// is expensive" and "the software rasteriser is expensive".
//
// Compiled out by default, so the shipped build is byte-for-byte unaffected.
#ifdef HF_PROFILE
double hf_prof_rebuild_us = 0.0, hf_prof_rebuild_max = 0.0;
long hf_prof_rebuilds = 0;
double hf_prof_geometry_us = 0.0;
long hf_prof_hits = 0;
double hf_prof_chunk_us = 0.0;
long hf_prof_chunks = 0;
// Per-pass totals inside one rebuild: 0 blit, 1 scars, 2 charred rims, 3 bores
// erased, 4 splits and heat.
double hf_prof_pass_us[8];
// And the primitives those passes issue, which is the other half of the
// question: a cost that tracks the number of lines drawn is a different animal
// from one that tracks the number of pixels painted.
long hf_prof_lines = 0, hf_prof_fans = 0, hf_prof_tris = 0;
static double hf_prof_mark_t;
#define PROF_T0() const double _pt0 = hf_now()
#define PROF_ADD(field, since)                                                                     \
  do {                                                                                             \
    (field) += (hf_now() - (since)) * 1e6;                                                         \
  } while (0)
#define PROF_MARK(i)                                                                               \
  do {                                                                                             \
    const double _n = hf_now();                                                                    \
    hf_prof_pass_us[i] += (_n - hf_prof_mark_t) * 1e6;                                             \
    hf_prof_mark_t = _n;                                                                           \
  } while (0)
#define PROF_RESET_MARK() (hf_prof_mark_t = hf_now())
#else
#define PROF_T0() ((void)0)
#define PROF_ADD(field, since) ((void)0)
#define PROF_MARK(i) ((void)0)
#define PROF_RESET_MARK() ((void)0)
#endif

// ── instance lifecycle ───────────────────────────────────────────────────────

// Shield and armour pools scale with the hull class. A flat pool was the first
// attempt and it made fighters absurd: 210 points of padding on top of a
// thirteen-module hull meant a swarm of them took longer to kill than a
// destroyer, which is exactly backwards.
static void durability_for_size(hf_size_class size, float *shield, float *armor) {
  static const float SH[HF_SIZE_COUNT] = {14.0f, 32.0f, 60.0f, 118.0f, 205.0f};
  static const float AR[HF_SIZE_COUNT] = {12.0f, 28.0f, 56.0f, 108.0f, 186.0f};
  const int i = (size >= 0 && size < HF_SIZE_COUNT) ? (int)size : 1;
  *shield = SH[i];
  *armor = AR[i];
}

// The helm's answer to "how long does this hull take to obey", in the same units
// the reference frames are measured in: seconds to cross most of the way to the
// commanded setting. Kept as a rate per second of simulation rather than as a
// time constant because that is what the two integrators below need, and because
// a rate reads honestly at the extremes — a fighter's 6 is "immediately" and a
// capital's 0.9 is "you can watch it happen".
float hf_ship_spool(const hf_ship_design *d) {
  const int size = d ? (int)d->size : (int)HF_SIZE_FRIGATE;
  switch (size) {
    case HF_SIZE_FIGHTER: return 6.0f;
    case HF_SIZE_FRIGATE: return 3.4f;
    case HF_SIZE_DESTROYER: return 2.2f;
    case HF_SIZE_CRUISER: return 1.4f;
    default: return 0.9f;
  }
}

// One step of either integrator: move `cur` towards `want`, never overshooting.
// Both the drive and the thrusters use it, so the two cannot drift apart in how
// heavy they feel.
//
// Shutting down is three times faster than winding up, and that asymmetry is the
// whole reason the helm feels like a helm rather than like a dial that someone
// turns slowly both ways. Closing a throttle is quick — the turbine spins down
// and the thrust is gone — while bringing a cold drive up to power is not, and
// the same is true of a manoeuvring thruster answering the stick. It also keeps
// "slow astern" usable: the order to back down has to get through the drive
// being wound up ahead of it, and at the winding-up rate alone that took most of
// a second of coasting before the retros bit at all.
float hf_ship_spool_step(float cur, float want, float rate, float dt) {
  const float step = (fabsf(want) > fabsf(cur) ? rate : rate * 3.0f) * dt;
  const float d = want - cur;
  if (d > step) return cur + step;
  if (d < -step) return cur - step;
  return want;
}

void hf_ship_attach(hf_ship *s, const hf_ship_design *d, float x, float y, float rot) {
  memset(s, 0, sizeof *s);
  s->design = d;
  s->x = x;
  s->y = y;
  s->rot = rot;
  if (d) durability_for_size(d->size, &s->shield_max, &s->armor_max);
  hf_ship_heal(s);
}

void hf_ship_heal(hf_ship *s) {
  const hf_ship_design *d = s->design;
  if (!d) return;
  for (int i = 0; i < d->n_mods; i++) {
    s->hp[i] = (uint8_t)(d->mods[i].hp_max > 255 ? 255 : d->mods[i].hp_max);
    s->hp_ceil[i] = s->hp[i];
    s->alive[i] = 1;
  }
  s->n_alive = d->n_mods;
  s->shield = s->shield_max;
  s->destroyed = false;
  // Fresh plating all round, distributed from the ship's budget.
  hf_ship_distribute_armor(s);
  hf_ship_refresh_armor(s);
  memset(s->fire, 0, sizeof s->fire);
  memset(s->cook, 0, sizeof s->cook);
  s->fire_carry = 0.0f;
  s->spread_acc = 0.0f;
  s->decay_carry = 0.0f;
  s->n_fires = 0;
  s->burn = 0.0f;
  s->flash = 0.0f;
  s->dirty = true;
  memset(s->dmg_marks, 0, sizeof s->dmg_marks);
  memset(s->dmg_vis, 0, sizeof s->dmg_vis);
  s->burn_emit = 0.0f;
  s->fire_emit = 0.0f;
  s->burn_from = -1;
  s->fuse = 0.0f;
  s->breaking = HF_CATA_NONE;
}

void hf_ship_scale(hf_ship *s, float module_mul, float shield_mul, float armor_mul) {
  const hf_ship_design *d = s->design;
  if (!d) return;
  for (int i = 0; i < d->n_mods; i++) {
    int hp = (int)((float)d->mods[i].hp_max * module_mul + 0.5f);
    // The hit point field is a byte. Saturating is the honest failure: a
    // module that cannot be killed is a bug, but a module that wraps to zero
    // hit points is a worse one.
    if (hp > 255) hp = 255;
    if (hp < 1) hp = 1;
    s->hp[i] = (uint8_t)hp;
    s->hp_ceil[i] = (uint8_t)hp;
  }
  s->shield_max *= shield_mul;
  s->shield = s->shield_max;
  // Armour scales per plate, so a hull that has already lost plating does not
  // get it back by taking an upgrade: the fraction of each plate that is left
  // is the fraction it keeps.
  s->armor_max *= armor_mul;
  for (int i = 0; i < d->n_mods; i++) {
    s->armor_mod_max[i] *= armor_mul;
    s->armor_mod[i] *= armor_mul;
  }
  hf_ship_refresh_armor(s);
}

void hf_ship_tick_shield(hf_ship *s, float dt, float regen_per_second) {
  if (s->shield_hit > 0.0f) s->shield_hit = fmaxf(0.0f, s->shield_hit - dt * 3.0f);
  // A ripple crosses the bubble in well under a second; any longer and the
  // player is reading history rather than being told where they are being shot
  // from right now.
  for (int i = 0; i < HF_SHIELD_RIPPLES; i++) {
    if (s->ripples[i].age < 1.0f) s->ripples[i].age = fminf(1.0f, s->ripples[i].age + dt * 2.6f);
  }
  if (s->shield_break > 0.0f) s->shield_break = fmaxf(0.0f, s->shield_break - dt * 1.4f);

  if (s->shield_delay > 0.0f) {
    s->shield_delay -= dt;
    if (s->shield_delay <= 0.0f) {
      s->shield_delay = 0.0f;
      // Coming back from a collapse is its own state, so the bubble can show
      // the difference between "topping up" and "reforming".
      if (s->shield_state == HF_SHIELD_BROKEN) s->shield_state = HF_SHIELD_RISING;
    }
  }

  if (s->shield_delay > 0.0f || s->shield_max <= 0.0f) return;

  if (s->shield < s->shield_max) {
    // Slower while reforming: the first half of a broken shield takes longer
    // than the last half of a topped-up one.
    const float rate = (s->shield_state == HF_SHIELD_RISING) ? regen_per_second * 0.6f : regen_per_second;
    s->shield = fminf(s->shield_max, s->shield + rate * dt);
  }

  if (s->shield >= s->shield_max - 0.01f) {
    s->shield = s->shield_max;
    s->shield_state = HF_SHIELD_UP;
  }
}

bool hf_ship_shield_visible(const hf_ship *s) {
  if (s->shield_max <= 0.0f) return false;
  if (s->shield > 0.0f) return true;
  // A broken shield still shows while it is reforming, so the player can see
  // it coming back rather than guessing from the bar.
  return s->shield_state == HF_SHIELD_RISING || s->shield_break > 0.0f;
}

void hf_ship_detach(hf_ship *s) {
  if (s->damaged) hf_sprite_free(s->damaged);
  s->damaged = NULL;
  s->design = NULL;
  s->n_alive = 0;
}

bool hf_ship_world_to_local(const hf_ship *s, float wx, float wy, float *lx, float *ly) {
  if (!s->design) return false;
  const float dx = wx - s->x, dy = wy - s->y;
  // Inverse of the rotate used when drawing: screen angles run clockwise.
  const float c = cosf(-s->rot), sn = sinf(-s->rot);
  *lx = dx * c - dy * sn;
  *ly = dx * sn + dy * c;
  return true;
}

float hf_ship_hull_fraction(const hf_ship *s) {
  if (!s->design || s->design->n_mods == 0) return 0.0f;
  return (float)s->n_alive / (float)s->design->n_mods;
}

const hf_sprite *hf_ship_sprite(const hf_ship *s) {
  if (s->damaged) return s->damaged;
  return s->design ? s->design->sprite : NULL;
}

// ── artwork with the dead modules cut out ────────────────────────────────────

// A deterministic per-module hash, so the ragged edge of a given hole is the
// same every time the same ship is shot in the same place.
// Is this pixel still part of an intact, living module?
static bool pixel_is_living_hull(const hf_ship *s, float x, float y) {
  const int m = hf_ship_module_at_pixel(s->design, (int)x, (int)y);
  return m >= 0 && s->alive[m];
}

// Builds the two polygons that make up one destroyed module's hole: the bore
// that gets punched through, and the charred rim around it.
//
// Split from the drawing so the whole rebuild can be done in two passes with a
// single blend-mode change each. Drawing them module by module meant two mode
// switches per dead module, and since every rebuild redraws every hole, the
// cost of a hit grew with the number of holes already in the ship: 380
// microseconds a hit, and rising as the fight went on.
//
// Returns false when this module's death does **not** open a hole. That is the
// answer to "может сделать повреждение и откол модулей по обшивке, но не
// внутри?": a module buried under living plating dies as a burnt crater, and the
// cavity only opens where the module is exposed — to vacuum, or to a cavity a
// neighbouring hit already opened. The caller draws the charred disc either way
// and erases only when this says there is something to erase.
static bool bore_geometry(const hf_ship *s, int idx, SDL_FPoint *bore, SDL_FPoint *charred, int seg) {
  const hf_ship_design *d = s->design;
  const hf_module *m = &d->mods[idx];
  const float cx = (float)m->px + (float)m->pw * 0.5f;
  const float cy = (float)m->py + (float)m->ph * 0.5f;

  // How much of this module's neighbourhood is gone, and which way it is gone.
  //
  // Two different things count, and they are what decides whether the hole is
  // on the skin or inside the hull:
  //
  //   * a vacuum neighbour — the module is plating, and its hole is a bite out
  //     of the silhouette, which is the one edge the eye reads at any zoom;
  //   * a dead neighbour — the module is the lip of a cavity that is already
  //     open, so it opens into that cavity and the two become one.
  //
  // A module with neither is buried, and buries its damage with it.
  static const float NX[8] = {-0.7071f, 0.0f, 0.7071f, -1.0f, 1.0f, -0.7071f, 0.0f, 0.7071f};
  static const float NY[8] = {-0.7071f, -1.0f, -0.7071f, 0.0f, 0.0f, 0.7071f, 1.0f, 0.7071f};
  int dead_nbrs = 0, live_nbrs = 0, void_nbrs = 0;
  float ox = 0.0f, oy = 0.0f;
  for (int k = 0; k < 8; k++) {
    const uint8_t nb = m->nbr[k];
    if (nb == HF_MOD_NONE) {
      void_nbrs++;
      ox += NX[k];
      oy += NY[k];
      continue;
    }
    if (s->alive[nb]) {
      live_nbrs++;
      continue;
    }
    dead_nbrs++;
    // Weaker than vacuum: a cavity beside the module is a way out, but the
    // silhouette is still the direction the hole wants to open in.
    ox += NX[k] * 0.7f;
    oy += NY[k] * 0.7f;
  }
  const int total_nbrs = dead_nbrs + live_nbrs + void_nbrs;
  const int exposed_nbrs = dead_nbrs + void_nbrs;
  const float openness = total_nbrs > 0 ? (float)exposed_nbrs / (float)total_nbrs : 0.0f;

  if (exposed_nbrs == 0) {
    // Buried plate. What the player sees is a plate that has burned out, not a
    // window into the deck: a small dark crater, and no hole at all. It is also
    // why a penetrating hit under the skin does not leave a floating ring of
    // metal around a hole — there is nothing to erase where there is nothing
    // exposed.
    const float r = (float)m->pw * 0.24f;
    for (int i = 0; i < seg; i++) {
      const float a = 6.2831853f * (float)i / (float)seg;
      const uint32_t n = hf_mod_hash(d->seed ^ 0x51ed2701ULL, idx * 31 + i);
      const float k = 0.86f + 0.28f * (float)(n % 256u) / 255.0f;
      // The crater sits on the module's own centre — there is no exposed side
      // to lean it towards — and the rim collapses onto it where it would fall
      // on vacuum, exactly as a through-hole's rim does.
      const float rx = cx + cosf(a) * r * k;
      const float ry = cy + sinf(a) * r * k;
      bore[i] = (SDL_FPoint){rx, ry};
      charred[i] = pixel_is_living_hull(s, rx, ry) ? (SDL_FPoint){rx, ry} : (SDL_FPoint){cx, cy};
    }
    return false;
  }

  // Open: the hole leans toward the way out, so plating tears at the skin and a
  // cavity grows from the side it already opened. Without this a module's hole
  // was always centred in its cell, which is what put round punctures in the
  // middle of a deck.
  // Applied as an offset of the centre, so the rim and the bore move together
  // and the charred lip stays on the metal side of the tear.
  {
    const float l = sqrtf(ox * ox + oy * oy);
    if (l > 1e-4f) {
      ox /= l;
      oy /= l;
    } else {
      ox = oy = 0.0f;
    }
  }
  // How far towards the opening the hole's centre moves, in cells. A module
  // with the vacuum on one side of it tears right at the skin; one that only
  // faces a small cavity leans less, because it is opening into a hole rather
  // than off the edge of the ship.
  const float lean = (float)m->pw * (0.14f + 0.22f * openness);
  const float hx = cx + ox * lean, hy = cy + oy * lean;

  for (int i = 0; i < seg; i++) {
    const float a = 6.2831853f * (float)i / (float)seg;
    const float ca = cosf(a), sa = sinf(a);
    // A second, independent hash stream: the hole's shape must not be
    // correlated with anything else about the module.
    const uint32_t n = hf_mod_hash(d->seed ^ 0x51ed2701ULL, idx * 31 + i);
    const float k = 0.90f + 0.22f * (float)(n % 256u) / 255.0f;

    // Hole shape depends on the neighbourhood.
    //
    // An isolated hit is a round puncture: a circle inscribed in its cell,
    // which leaves the surrounding plating intact. But circles never cover the
    // corners of a square cell, so a cluster of round holes left a lattice of
    // surviving metal between them and a wreck read as if it had been drilled
    // rather than torn open. As more neighbours die the shape therefore
    // squares off, and a fully surrounded cell removes its whole cell — the
    // cavity becomes one ragged opening.
    float circle_r = (float)m->pw * (0.42f + 0.10f * openness) * k;
    float square_r = (float)m->pw * 0.54f / fmaxf(fabsf(ca), fabsf(sa));
    // At the bow and the stern the hull narrows faster than the grid does: a
    // module there is wider than the ship is at that row, so a cut the size of
    // the module takes the whole width of the nose and leaves a step where the
    // silhouette was tapering. The user's report was that the nose comes apart
    // crooked. The cut is therefore held to the hull's own half-width at the
    // module's row — with a little room for the plating that overhangs the grid
    // — which turns a straight bite across the bow into a wedge that follows it.
    {
      const int row = m->gy;
      if (row >= 0 && row < s->design->gh) {
        const float hw_local = s->design->halfw[row] * (float)HF_PX_PER_CELL;
        const float limit = hw_local * 1.15f;
        if (circle_r > limit) circle_r = limit;
        if (square_r > limit) square_r = limit;
      }
    }
    const float r = circle_r + (square_r - circle_r) * openness;
    const float rc = r + HF_BORE_RIM_PX;
    const float rcx = hx + ca * rc, rcy = hy + sa * rc;

    bore[i] = (SDL_FPoint){hx + ca * r, hy + sa * r};
    // The rim collapses onto the bore: a hole is a hole. It used to sit a pixel
    // and a half outside it and be filled dark, which drew a contour around
    // every opening — and the user's report was exactly that, contours left
    // behind by the knocked-out pieces. What should read as torn metal was
    // reading as a line drawing of torn metal. The ragged shape is still there
    // — it is the bore's own radius, squared off by how open the cavity is —
    // and the scorching now comes from the module's own damage tier.
    charred[i] = bore[i];
    (void)rcx;
    (void)rcy;
  }
  return true;
}

// ── visible damage on the modules that are still alive ───────────────────────
//
// The hole pass above answers "what is gone". This answers the other half, and
// it is the half that was missing: a hull at one percent looked brand new until
// the instant each plate vanished, so the last few seconds of a fight — the
// part worth watching — were the least readable.
//
// Three things degrade, and they degrade at different rates on purpose:
//
//   * soot, which follows the hits. One bit per octant of the cell records the
//     directions fire has come from, so a plate being raked from one side
//     chars on that side and a plate caught in a crossfire chars all over.
//   * splits, which widen with hit points lost rather than with hits taken, so
//     the module that is about to fail is the one that looks about to fail.
//   * light through the splits, only in the critical tier. This is the signal
//     the player actually aims by: it blooms, so it is visible at game zoom
//     where a one-pixel crack is not.
//
// A living hull gets wounds instead: the same geometry in wet reds, with a
// sheen along the top of each wound and a couple of runs weeping aft. Char on
// something grown reads as a texture bug; a wound reads as a wound.

// The drawn state of a module, packed into dmg_vis so a rebuild happens only
// when the picture changes.
#define HF_VIS_TIER(v) ((int)((v) >> 6))
#define HF_VIS_STEP(v) ((int)(((v) >> 4) & 3))
#define HF_VIS_HITS(v) ((int)((v) & 15))

int hf_ship_module_tier(const hf_ship *s, int idx) {
  if (!s->design || idx < 0 || idx >= s->design->n_mods) return HF_DMG_PRISTINE;
  if (!s->alive[idx]) return HF_DMG_CRITICAL;
  const int hp_max = s->design->mods[idx].hp_max > 0 ? s->design->mods[idx].hp_max : 1;
  const float f = (float)s->hp[idx] / (float)hp_max;
  if (f >= 0.995f) return HF_DMG_PRISTINE;
  if (f >= 0.62f) return HF_DMG_SCARRED;
  if (f >= 0.30f) return HF_DMG_GOUGED;
  return HF_DMG_CRITICAL;
}

// Which octant of the cell an incoming hit came from, in the hull's own frame.
static int octant_of(float lx, float ly) {
  const float a = atan2f(ly, lx);
  int oct = (int)floorf((a + 3.14159265f) / 0.78539816f);
  if (oct < 0) oct = 0;
  if (oct > 7) oct = 7;
  return oct;
}

// Records a hit on a living module and reports whether the *drawn* state of
// the hull changed. This is the whole cheapness argument: a hull under fire
// rebuilds its artwork when a plate gains a new scar direction, crosses into a
// worse tier, or visibly chews further — a handful of times over a plate's
// life — and not once per round that lands.
static bool note_module_hit(hf_ship *s, int idx, float from_lx, float from_ly) {
  const uint8_t bit = (uint8_t)(1u << (unsigned)octant_of(from_lx, from_ly));
  const bool new_octant = (s->dmg_marks[idx] & bit) == 0;
  s->dmg_marks[idx] |= bit;

  const uint8_t prev = s->dmg_vis[idx];
  int hits = HF_VIS_HITS(prev);
  if (hits < 15) hits++;
  // One drawn step per two hits, so a plate under sustained fire visibly
  // blackens while a single scratch does not repaint the ship.
  const int step = hits >= 11 ? 3 : (hits >= 6 ? 2 : (hits >= 2 ? 1 : 0));
  const int tier = hf_ship_module_tier(s, idx);
  s->dmg_vis[idx] = (uint8_t)((tier << 6) | (step << 4) | hits);
  return new_octant || step != HF_VIS_STEP(prev) || tier != HF_VIS_TIER(prev);
}

// An irregular patch, so soot does not read as a dark square stamped on a grid
// of cells. Sampled per module and per pass index, which is what keeps a hull
// looking the same in every run.
static void soot_patch(SDL_Renderer *ren, float cx, float cy, float r, float squash, uint32_t h, SDL_FColor core,
                       SDL_FColor edge) {
  enum { SEG = 9 };
  SDL_FPoint pts[SEG];
  SDL_FColor cols[SEG];
  for (int i = 0; i < SEG; i++) {
    const float a = 6.2831853f * (float)i / (float)SEG;
    const uint32_t n = hf_mod_hash(0x7a11c0deULL ^ h, i * 7 + 3);
    const float k = 0.74f + 0.52f * (float)(n % 256u) / 255.0f;
    pts[i] = (SDL_FPoint){cx + cosf(a) * r * k, cy + sinf(a) * r * k * squash};
    cols[i] = edge;
  }
  hf_fan(ren, pts, cols, SEG, core);
}

// A module's bite, cached for one rebuild. `idx` is -1 for an unused slot.
typedef struct {
  int idx;
  float cx, cy, r; // centre and radius of the bite, for the glow and the ribs
  SDL_FPoint bite[9], torn[9];
} hf_bite_geo;

// Defined below the scar pass that uses it.
static int module_hit_direction(const hf_ship *s, int idx, float *mx, float *my);
static bool live_bite(const hf_ship *s, int idx, SDL_FPoint *bite, SDL_FPoint *rim, int seg, float *out_cx,
                      float *out_cy, float *out_r);

// The scar a live module carries. Drawn in two passes by the caller: the soot
// and the wounds before the holes are cut, the bites and their light after, so
// a bite cannot be erased by a neighbouring bore.
static void draw_module_scar(SDL_Renderer *ren, const hf_ship_design *d, const hf_ship *s, int idx, bool metal) {
  const hf_module *m = &d->mods[idx];
  const uint8_t vis = s->dmg_vis[idx];
  const int tier = HF_VIS_TIER(vis), step = HF_VIS_STEP(vis);
  if (tier <= 0 && step <= 0) return;

  const float c = (float)HF_PX_PER_CELL;
  float mx, my;
  const int marked = module_hit_direction(s, idx, &mx, &my);
  const float cx = (float)m->px + c * 0.5f, cy = (float)m->py + c * 0.5f;
  const uint32_t h = hf_mod_hash(d->seed, idx);
  const float surrounded = (float)marked / 8.0f;

  if (metal) {
    // Soot: the quiet layer. It accumulates under everything else and it is
    // deliberately not the reading — a plate that is only darker is a plate
    // in shadow, and a hull full of them just looks dim.
    const int a = 88 + 26 * tier + 8 * step + (int)(22.0f * surrounded);
    const float r = c * (0.28f + 0.05f * (float)(tier + step) + 0.05f * surrounded);
    soot_patch(ren, cx + mx * c * 0.18f, cy + my * c * 0.18f, r, 0.86f, h, hf_rgba(20, 14, 11, a > 165 ? 165 : a),
               hf_rgba(20, 14, 11, 0));
    // A hotter stain where the rounds went in, so a plate that is still being
    // shot reads as fresh even when the soot around it is old.
    soot_patch(ren, cx + mx * c * 0.30f, cy + my * c * 0.30f, c * (0.19f + 0.05f * (float)step), 0.9f,
               h ^ 0x5bd1e995u, hf_rgba(10, 7, 6, 96 + 18 * tier), hf_rgba(10, 7, 6, 0));
  } else {
    // Wounds. Dark red, wet, and never a square: the same soot patch in a
    // different palette, which is what keeps one hull's damage recognisable as
    // the same model's work.
    const int a = 118 + 30 * tier + 10 * step;
    const float r = c * (0.28f + 0.06f * (float)(tier + step) + 0.05f * surrounded);
    soot_patch(ren, cx + mx * c * 0.18f, cy + my * c * 0.18f, r, 0.8f, h, hf_rgba(84, 10, 20, a),
               hf_rgba(52, 6, 14, 0));
    // The sheen along the lit edge of the wound: this is the "wet", and it is
    // one pixel of near-white against dark red, which is the one contrast that
    // survives being scaled down.
    hf_line(ren, cx + mx * c * 0.34f - 1.4f, cy + my * c * 0.34f - 1.6f, cx + mx * c * 0.05f + 1.2f,
            cy + my * c * 0.05f - 1.8f, hf_rgba(232, 168, 176, 120 + 22 * tier));
    // Weeping: two runs sliding aft out of the wound. A wound that does not
    // run is a decal.
    for (int k = 0; k < 1 + tier / 2; k++) {
      const float ox = ((k == 0) ? -1.6f : 1.5f) + (float)((h >> (k * 5)) % 3u) - 1.0f;
      const float y0 = cy + my * c * 0.22f + 1.0f;
      hf_line(ren, cx + ox, y0, cx + ox + 0.4f, y0 + 1.6f + 0.9f * (float)step, hf_rgba(120, 14, 26, 150));
    }
    // Pale tissue at the rim: a living hull that has been opened goes grey
    // before it goes black, and this is what stops a wounded swarm hull from
    // reading as a metal ship with red paint on it.
    if (tier >= HF_DMG_GOUGED) {
      hf_line(ren, cx - mx * c * 0.30f - 1.0f, cy - my * c * 0.30f, cx - mx * c * 0.30f + 1.0f,
              cy - my * c * 0.30f + 1.0f, hf_rgba(196, 168, 170, 110));
    }
  }
}

// Where the hits on a module have been coming from, averaged. Returns how many
// of the eight directions have been seen, and always writes a direction.
static int module_hit_direction(const hf_ship *s, int idx, float *mx, float *my) {
  const uint8_t marks = s->dmg_marks[idx];
  float x = 0.0f, y = 0.0f;
  int marked = 0;
  for (int oct = 0; oct < 8; oct++) {
    if (!(marks & (1u << (unsigned)oct))) continue;
    const float a = -3.14159265f + ((float)oct + 0.5f) * 0.78539816f;
    x += cosf(a);
    y += sinf(a);
    marked++;
  }
  if (marked == 0) {
    // Never hit but hurt by a blast: burn from a hash direction, so the plate
    // still looks damaged instead of uniformly grey.
    const float a = (float)(hf_mod_hash(s->design->seed, idx) % 628u) * 0.01f;
    x = cosf(a);
    y = sinf(a);
    marked = 1;
  }
  const float len = sqrtf(x * x + y * y);
  if (len > 1e-4f) {
    x /= len;
    y /= len;
  }
  *mx = x;
  *my = y;
  return marked;
}

// What has been blown off a module that is still alive: the bite, and the torn
// plating around it.
//
// This is the part that actually reads. A darker plate reads as a plate in
// shadow; a bite reads as a bite, because it takes a piece of the hull's own
// outline with it and there is space where the armour used to be. On a module
// at the edge of the silhouette the bite is pushed out through the edge; on an
// interior module it opens a puncture with the frame still behind it.
//
// Returns false when this module has nothing bitten off it yet.
static bool live_bite(const hf_ship *s, int idx, SDL_FPoint *bite, SDL_FPoint *rim, int seg, float *out_cx,
                      float *out_cy, float *out_r) {
  const hf_ship_design *d = s->design;
  const hf_module *m = &d->mods[idx];
  const uint8_t vis = s->dmg_vis[idx];
  const int tier = HF_VIS_TIER(vis), step = HF_VIS_STEP(vis);
  if (tier <= HF_DMG_PRISTINE) return false;

  const float c = (float)HF_PX_PER_CELL;
  const uint32_t h = hf_mod_hash(d->seed ^ 0x1b873593ULL, idx * 29);

  // Which way the hull is open around this cell. Slots with no module are
  // vacuum or the margin outside the silhouette.
  static const float NX[8] = {-0.7071f, 0.0f, 0.7071f, -1.0f, 1.0f, -0.7071f, 0.0f, 0.7071f};
  static const float NY[8] = {-0.7071f, -1.0f, -0.7071f, 0.0f, 0.0f, 0.7071f, 1.0f, 0.7071f};
  float ox = 0.0f, oy = 0.0f;
  int open = 0;
  for (int k = 0; k < 8; k++) {
    if (m->nbr[k] != HF_MOD_NONE) continue;
    ox += NX[k];
    oy += NY[k];
    open++;
  }

  float push, r;
  if (open > 0) {
    // On the edge of the hull even a light hit takes a chip out of the
    // outline, because the outline is the one thing the eye reads at any zoom.
    const float l = sqrtf(ox * ox + oy * oy) + 1e-4f;
    ox /= l;
    oy /= l;
    push = c * 0.38f;
    r = c * ((tier >= HF_DMG_CRITICAL) ? 0.44f : (tier >= HF_DMG_GOUGED ? 0.30f : 0.17f));
  } else {
    // Interior plate has to be opened further before it is worth a hole: a
    // light hit inside the hull is a scorch, not a puncture.
    if (tier < HF_DMG_GOUGED) return false;
    float hx, hy;
    module_hit_direction(s, idx, &hx, &hy);
    ox = hx;
    oy = hy;
    push = c * 0.15f;
    r = c * ((tier >= HF_DMG_CRITICAL) ? 0.30f : 0.17f);
  }

  const float cx = (float)m->px + c * 0.5f + ox * push;
  const float cy = (float)m->py + c * 0.5f + oy * push;
  const float grow = 0.82f + 0.14f * (float)step;

  for (int i = 0; i < seg; i++) {
    const float a = 6.2831853f * (float)i / (float)seg;
    const uint32_t n = hf_mod_hash(h, i * 13 + 5);
    const float k = (0.76f + 0.48f * (float)(n % 256u) / 255.0f) * grow;
    const float px = cx + cosf(a) * r * k, py = cy + sinf(a) * r * k * 0.94f;
    bite[i] = (SDL_FPoint){px, py};
    // Scorch goes on metal, not on vacuum: where the torn edge faces open
    // space the rim collapses back onto the bite rather than smearing soot
    // over the starfield. Same rule the holes use.
    const float rx = cx + cosf(a) * (r * k + HF_BORE_RIM_PX);
    const float ry = cy + sinf(a) * (r * k * 0.94f + HF_BORE_RIM_PX);
    rim[i] = pixel_is_living_hull(s, rx, ry) ? (SDL_FPoint){rx, ry} : bite[i];
  }

  if (out_cx) *out_cx = cx;
  if (out_cy) *out_cy = cy;
  if (out_r) *out_r = r * grow;
  return true;
}

// Splits, the light through them, and the frame showing behind a bite. Drawn
// after the erases so nothing takes them back off, and drawn bright so the
// bloom pass lifts them — at eight pixels a cell, a crack that is merely dark
// is invisible, and the glow is the only part of this the player can aim by.
static void draw_module_splits(SDL_Renderer *ren, const hf_ship_design *d, const hf_ship *s, int idx,
                               const hf_bite_geo *geo, bool metal) {
  const uint8_t vis = s->dmg_vis[idx];
  const int tier = HF_VIS_TIER(vis), step = HF_VIS_STEP(vis);
  if (tier < HF_DMG_SCARRED && step <= 0) return;

  const hf_module *m = &d->mods[idx];
  const float c = (float)HF_PX_PER_CELL;
  const float cx = (float)m->px + c * 0.5f, cy = (float)m->py + c * 0.5f;
  const uint32_t h = hf_mod_hash(d->seed ^ 0x9e3779b9ULL, idx * 13);

  const bool bitten = geo != NULL;
  const float bx = bitten ? geo->cx : cx;
  const float by = bitten ? geo->cy : cy;
  const float br = bitten ? geo->r : 0.0f;

  // The frame behind a bite. Erasing a cell of plating to vacuum reads as a
  // hole; a hole with ribs across it reads as a hull that is coming apart and
  // has not finished, which is exactly the state this is here to show.
  if (bitten) {
    const SDL_FColor rib = metal ? hf_rgba(206, 214, 228, 150) : hf_rgba(214, 200, 178, 150);
    const uint32_t n = hf_mod_hash(h, 991);
    const float a = 6.2831853f * (float)(n % 256u) / 255.0f;
    const float dx = cosf(a), dy = sinf(a);
    for (int k = -1; k <= 1; k++) {
      const float ox = -dy * (float)k * br * 0.42f;
      const float oy = dx * (float)k * br * 0.42f;
      hf_line(ren, bx + ox - dx * br * 0.62f, by + oy - dy * br * 0.62f, bx + ox + dx * br * 0.62f,
              by + oy + dy * br * 0.62f, rib);
    }
  }

  if (tier < HF_DMG_GOUGED && step < 3) return;

  for (int k = 0; k < 2; k++) {
    const uint32_t n = hf_mod_hash(h, k * 31 + 7);
    const float a = 6.2831853f * (float)(n % 256u) / 255.0f;
    const float dx = cosf(a), dy = sinf(a);
    const float px_ = -dy, py_ = dx;
    // A split runs out from the bite towards the edge of the cell, and the
    // bend wanders further as the plate gets worse: a fresh crack is a line, a
    // fatal one is a fracture.
    const float inner = bitten ? br * 0.7f : c * 0.10f;
    const float outer = c * (0.34f + 0.06f * (float)(tier + step));
    const float bend = ((float)((n >> 8) % 200u) / 100.0f - 1.0f) * c * 0.20f;
    const float x0 = bx + dx * inner, y0 = by + dy * inner;
    const float x1 = bx + dx * (inner + outer) * 0.5f + px_ * bend, y1 = by + dy * (inner + outer) * 0.5f + py_ * bend;
    const float x2 = bx + dx * outer, y2 = by + dy * outer;

    if (tier >= HF_DMG_CRITICAL) {
      // A dark, wider split with light inside it. Two offset lines make the
      // width without a second blend mode, and the bright one is what blooms.
      const SDL_FColor glow = metal ? hf_rgba(255, 176, 74, 226) : hf_rgba(255, 104, 146, 226);
      hf_line(ren, x0 + px_, y0 + py_, x1 + px_, y1 + py_, hf_rgba(6, 5, 5, 220));
      hf_line(ren, x0 - px_, y0 - py_, x1 - px_, y1 - py_, hf_rgba(6, 5, 5, 220));
      hf_line(ren, x0, y0, x1, y1, glow);
      hf_line(ren, x1, y1, x2, y2, glow);
    } else {
      hf_line(ren, x0, y0, x1, y1, hf_rgba(8, 6, 6, 180));
      hf_line(ren, x1, y1, x2, y2, hf_rgba(8, 6, 6, 180));
    }
  }

  if (bitten) {
    // Heat behind the bite, in two stages: something smouldering inside a
    // blown-open cell is what a wounded hull looks like, and it is the only
    // part of this the player can act on. The critical stage is deliberately
    // the brightest thing on a wrecked hull.
    const bool critical = (tier >= HF_DMG_CRITICAL);
    const SDL_FColor core = metal ? hf_rgba(255, 158, 62, critical ? 196 : 96)
                                  : hf_rgba(255, 88, 132, critical ? 186 : 92);
    const SDL_FColor edge = metal ? hf_rgba(255, 104, 26, 0) : hf_rgba(220, 40, 100, 0);
    // Kept inside the bite: a glow that spills onto the neighbours reads as a
    // lamp rather than as damage.
    soot_patch(ren, bx, by, br * 0.78f + c * 0.04f, 1.0f, h ^ 0x2545f491u, core, edge);
  }
}

// Rebuilding rather than patching in place is what makes the contour correct.
// Dilation grows outward from every opaque pixel, so running it twice on the
// same image would thicken the outline by another two pixels; starting from
// the design each time means it always comes out exactly once — and the new
// holes get outlined just as the hull is.
static bool rebuild_artwork(hf_ship *s, SDL_Renderer *ren) {
  const hf_ship_design *d = s->design;
  if (!d || !d->sprite) return false;

  if (!s->damaged) {
    s->damaged = hf_sprite_new(ren, d->sprite_w, d->sprite_h);
    if (!s->damaged) return false;
  }

  // Start from the hull exactly as designed — contour and all — and cut the
  // holes into that copy.
  //
  // An earlier version rebuilt from the un-contoured source and re-traced the
  // contour with a dilation pass after every hit. It was correct, and it cost
  // 380 microseconds a hit: dilation touches every pixel of the sprite through
  // a 5x5 window, which is fine once at bake time and ruinous per hit. There
  // is no need for it here at all, because the contour is already in the
  // source and each hole draws its own rim.
  enum { SEG = 11, BSEG = 9 };
  SDL_FPoint bore[SEG], charred[SEG];
  const bool metal = (d->material != HF_MAT_FLESH);
  PROF_T0();
  PROF_RESET_MARK();

  // Every module that has lost plating, and the shape of what it lost.
  //
  // Computed once per rebuild and used by all three passes that need it: the
  // shape cannot change between them, and recomputing it per pass was around a
  // third of the cost of rebuilding a shot-up hull. Static rather than on the
  // stack because a full cache is 36 KB, and this runs inside the battle tick
  // where the stack is already carrying the whole battle.
  static hf_bite_geo s_bites[HF_MOD_MAX];
  int n_bites = 0;

  hf_sprite_begin(ren, s->damaged);
  hf_sprite_draw(ren, d->sprite, (float)d->sprite_w * 0.5f, (float)d->sprite_h * 0.5f, 0.0f, 1.0f, HF_WHITE_F);
  // The blit alone. This is the one part of a rebuild that is unambiguously
  // fill — it touches every pixel of the sprite and draws nothing else — so it
  // is the part that separates "the cost tracks the picture" from "the cost
  // tracks the number of things drawn on it".
  PROF_MARK(0);

  // Pass zero: the soot and the wounds on the modules that are still there —
  // the quiet layer, laid down under everything else.
  for (int i = 0; i < d->n_mods; i++) {
    if (!s->alive[i]) continue;
    draw_module_scar(ren, d, s, i, metal);
    hf_bite_geo *geo = &s_bites[n_bites];
    if (!live_bite(s, i, geo->bite, geo->torn, BSEG, &geo->cx, &geo->cy, &geo->r)) continue;
    geo->idx = i;
    n_bites++;
  }
  PROF_MARK(1);

  // Pass one: every charred rim, blended onto the hull. Dead modules and live
  // ones that have lost plating both get one, because both leave a torn edge.
  for (int i = 0; i < d->n_mods; i++) {
    if (s->alive[i]) continue;
    // The crater is drawn whether or not it opens: a buried plate leaves a
    // burnt mark on the deck, and that mark is the whole of what its death
    // looks like until the hull around it is opened too.
    bore_geometry(s, i, bore, charred, SEG);
    hf_fan(ren, charred, NULL, SEG, hf_rgba(24, 18, 14, 195));
  }
  for (int b = 0; b < n_bites; b++) {
    hf_fan(ren, s_bites[b].torn, NULL, BSEG, metal ? hf_rgba(24, 18, 14, 200) : hf_rgba(58, 8, 16, 200));
  }
  PROF_MARK(2);

  // What the hull has actually lost, as opposed to what has been shot.
  //
  // This is the whole of "pieces should break off along the contour, and not
  // out of the interior". A module that dies inside a hull that is otherwise
  // whole leaves a burnt crater on the deck and *keeps its plating*: the plate
  // is buckled and blackened, and it is still there. What opens the hull is a
  // breach that reaches the outside, and the opening then walks inward one
  // module at a time as the modules in front of it die — so a ship is eaten
  // from its edge, the way a ship is.
  //
  // The rule is a flood from vacuum, at module granularity, over the grid the
  // damage model already uses: a module is open if it touches a cell that is
  // not part of the hull, or if it touches another open module that is dead.
  // Living modules are walls, which is what makes this erosion rather than
  // decay.
  uint8_t open[HF_MOD_MAX];
  {
    memset(open, 0, sizeof open);
    int queue[HF_MOD_MAX];
    int head = 0, tail = 0;
    for (int i = 0; i < d->n_mods; i++) {
      const hf_module *m = &d->mods[i];
      bool edge = false;
      // The neighbour table already holds "outside the hull" as HF_MOD_NONE and
      // the generator fills it for every cell, so this is the same test the
      // wreckage cutter uses to decide what is on the surface.
      for (int k = 0; k < 8 && !edge; k++) {
        if (m->nbr[k] == HF_MOD_NONE) edge = true;
      }
      if (edge && !s->alive[i]) {
        open[i] = 1;
        queue[tail++] = i;
      }
    }
    while (head < tail) {
      const int cur = queue[head++];
      const hf_module *m = &d->mods[cur];
      for (int k = 0; k < 8; k++) {
        const int nb = m->nbr[k];
        if (nb == HF_MOD_NONE || open[nb] || s->alive[nb]) continue;
        open[nb] = 1;
        if (tail < HF_MOD_MAX) queue[tail++] = nb;
      }
    }
  }

  // Pass two: every bite and every bore, written straight through.
  // BLENDMODE_NONE makes this an erase rather than a dark smear, and setting
  // it once for all of them is what keeps a rebuild cheap.
  //
  // This is the pass that carries the damage at game zoom. Whatever else is
  // drawn, a hole is the one thing the eye cannot mistake for shading: there
  // is space where the hull was.
  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
  // How a hull loses a piece depends on how many pieces it has.
  //
  // A cruiser is a grid of sixty modules and a ragged hole bored into one of
  // them reads as damage. A fighter is thirteen modules, one of them its whole
  // nose: the same hole is a third of the ship gone in a shape that matches
  // nothing, which is what the player has been reporting as crooked small
  // enemies since the beginning. At that size the grid *is* the panel layout, so
  // a module that dies takes its whole panel with it — a clean piece off, the
  // way a small craft actually comes apart.
  const bool whole_panels = d->size < HF_SIZE_DESTROYER;
  for (int i = 0; i < d->n_mods; i++) {
    if (s->alive[i] || !open[i]) continue;
    // Erase only where there is a way out — and "a way out" now means a path to
    // vacuum, not merely a dead neighbour. See the flood above.
    if (!bore_geometry(s, i, bore, charred, SEG)) continue;
    if (whole_panels) {
      const hf_module *m = &d->mods[i];
      hf_fill_rect(ren, (SDL_FRect){(float)m->px, (float)m->py, (float)m->pw, (float)m->ph}, hf_rgba(0, 0, 0, 0));
    } else {
      hf_fan(ren, bore, NULL, SEG, hf_rgba(0, 0, 0, 0));
    }
  }
  for (int b = 0; b < n_bites; b++) hf_fan(ren, s_bites[b].bite, NULL, BSEG, hf_rgba(0, 0, 0, 0));
  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
  PROF_MARK(3);

  // Pass three: the frame behind a bite, the splits, and the light through
  // them — on the modules that have not come off yet. After the erases,
  // because a split on the edge of a cavity must not be cut in half by its
  // neighbour's hole.
  {
    int b = 0;
    for (int i = 0; i < d->n_mods; i++) {
      if (!s->alive[i]) continue;
      const hf_bite_geo *geo = (b < n_bites && s_bites[b].idx == i) ? &s_bites[b++] : NULL;
      draw_module_splits(ren, d, s, i, geo, metal);
    }
  }

  hf_sprite_end(ren);
  PROF_MARK(4);

  s->rebuilds++;
  s->dirty = false;
#ifdef HF_PROFILE
  {
    const double d = (hf_now() - _pt0) * 1e6;
    hf_prof_rebuild_us += d;
    if (d > hf_prof_rebuild_max) hf_prof_rebuild_max = d;
    hf_prof_rebuilds++;
  }
#endif
  return true;
}

// ── finding what a hit cut loose ─────────────────────────────────────────────

// Groups the alive-but-unreachable modules into connected components and
// reports each as a chunk.
//
// `forced` marks modules that are unreachable for a structural reason the
// graph cannot express — everything outboard of a spar that has been shot
// through. They are subtracted from the flood *and* treated as unreachable, so
// a section that a spar was holding on comes off in the same hit that killed
// it, rather than waiting for the next hit to notice.
static int collect_chunks(hf_ship *s, hf_hit_result *r, const uint8_t *forced) {
  const hf_ship_design *d = s->design;

  uint8_t reachable_from[HF_MOD_MAX];
  if (forced) {
    uint8_t intact[HF_MOD_MAX];
    for (int i = 0; i < d->n_mods; i++) intact[i] = (uint8_t)(s->alive[i] && !forced[i]);
    hf_ship_connected(d, intact, reachable_from);
  } else {
    hf_ship_connected(d, s->alive, reachable_from);
  }

  uint8_t seen[HF_MOD_MAX];
  memset(seen, 0, sizeof seen);

  int found = 0;
  uint8_t stack[HF_MOD_MAX];

  for (int start = 0; start < d->n_mods; start++) {
    if (!s->alive[start] || reachable_from[start] || seen[start]) continue;
    if (found >= HF_MAX_CHUNKS) break;

    hf_chunk *ch = &r->chunks[found];
    memset(ch, 0, sizeof *ch);

    // Flood this component.
    int top = 0;
    stack[top++] = (uint8_t)start;
    seen[start] = 1;

    int minx = 1 << 20, miny = 1 << 20, maxx = -(1 << 20), maxy = -(1 << 20);
    float sx = 0.0f, sy = 0.0f;

    while (top > 0) {
      const int n = stack[--top];
      const hf_module *m = &d->mods[n];
      if (ch->n_mods < HF_MOD_MAX) ch->mods[ch->n_mods++] = (uint8_t)n;
      ch->hp += s->hp[n];
      sx += m->wx;
      sy += m->wy;
      if (m->px < minx) minx = m->px;
      if (m->py < miny) miny = m->py;
      if (m->px + m->pw > maxx) maxx = m->px + m->pw;
      if (m->py + m->ph > maxy) maxy = m->py + m->ph;

      for (int k = 0; k < 8; k++) {
        const uint8_t nb = d->mods[n].nbr[k];
        if (nb == HF_MOD_NONE || seen[nb] || !s->alive[nb] || reachable_from[nb]) continue;
        seen[nb] = 1;
        if (top < HF_MOD_MAX) stack[top++] = nb;
      }
    }

    if (ch->n_mods == 0) continue;
    ch->local_x = sx / (float)ch->n_mods;
    ch->local_y = sy / (float)ch->n_mods;

    // A small margin so the chunk keeps the contour pixels that trace it.
    const int margin = 3;
    ch->px = minx - margin < 0 ? 0 : minx - margin;
    ch->py = miny - margin < 0 ? 0 : miny - margin;
    int x1 = maxx + margin, y1 = maxy + margin;
    if (x1 > d->sprite_w) x1 = d->sprite_w;
    if (y1 > d->sprite_h) y1 = d->sprite_h;
    ch->pw = x1 - ch->px;
    ch->ph = y1 - ch->py;
    found++;
  }

  // HF_MAX_CHUNKS is a rendering budget, not a statement about the ship. If a
  // hull shatters into more pieces than that, the surplus is folded into the
  // last chunk rather than left orphaned: an alive module that is neither
  // reachable nor detached would stay painted on the hull forever.
  if (found == HF_MAX_CHUNKS) {
    hf_chunk *last = &r->chunks[found - 1];
    int minx = last->px, miny = last->py, maxx = last->px + last->pw, maxy = last->py + last->ph;
    for (int n = 0; n < d->n_mods; n++) {
      if (!s->alive[n] || reachable_from[n] || seen[n]) continue;
      seen[n] = 1;
      const hf_module *m = &d->mods[n];
      if (last->n_mods < HF_MOD_MAX) last->mods[last->n_mods++] = (uint8_t)n;
      last->hp += s->hp[n];
      if (m->px < minx) minx = m->px;
      if (m->py < miny) miny = m->py;
      if (m->px + m->pw > maxx) maxx = m->px + m->pw;
      if (m->py + m->ph > maxy) maxy = m->py + m->ph;
    }
    last->px = minx < 0 ? 0 : minx;
    last->py = miny < 0 ? 0 : miny;
    if (maxx > d->sprite_w) maxx = d->sprite_w;
    if (maxy > d->sprite_h) maxy = d->sprite_h;
    last->pw = maxx - last->px;
    last->ph = maxy - last->py;
  }

  r->n_chunks = found;
  return found;
}

// ── damage ───────────────────────────────────────────────────────────────────

// Nearest living module to a point in the local frame. Using nearest rather
// than an exact grid lookup means a hit that lands just off the hull, or in a
// hole that is already there, still finds something to break instead of
// silently doing nothing.
// How much plating a module of each kind carries, relative to the others. What
// is inside decides: a heavy armour cell is a slab, a fuel tank is a thin skin
// over something that burns, and a sensor mast is barely plated at all.
static float armor_weight(uint8_t kind) {
  switch (kind) {
  case HF_CELL_ARMOR_HEAVY:
    return 3.0f;
  case HF_CELL_ARMOR:
    return 2.0f;
  case HF_CELL_SPAR:
    return 1.3f;
  case HF_CELL_BRIDGE:
  case HF_CELL_REACTOR:
    return 1.0f;
  case HF_CELL_STRUCTURE:
    return 0.9f;
  case HF_CELL_WEAPON:
    return 0.8f;
  case HF_CELL_ENGINE:
  case HF_CELL_HANGAR:
    return 0.7f;
  case HF_CELL_FUEL:
  case HF_CELL_MAGAZINE:
    return 0.5f;
  case HF_CELL_SENSOR:
    return 0.4f;
  case HF_CELL_RCS:
    return 0.3f;
  default:
    return 0.7f;
  }
}

// Spreads the ship's armour budget over its modules and fills every plate. The
// budget is what the durability table and the upgrade cards always set, so the
// total a hull class carries is exactly what it carried before — what changed is
// that it now has a *place*.
void hf_ship_distribute_armor(hf_ship *s) {
  const hf_ship_design *d = s->design;
  if (!d) return;
  float total_w = 0.0f;
  for (int i = 0; i < d->n_mods; i++) total_w += armor_weight(d->mods[i].kind);
  if (total_w <= 0.0f) return;
  const float per_weight = s->armor_max / total_w;
  for (int i = 0; i < d->n_mods; i++) {
    const float m = per_weight * armor_weight(d->mods[i].kind);
    s->armor_mod_max[i] = m;
    s->armor_mod[i] = m;
  }
}

void hf_ship_refresh_armor(hf_ship *s) {
  const hf_ship_design *d = s->design;
  if (!d) return;
  float now = 0.0f;
  for (int i = 0; i < d->n_mods; i++) {
    if (s->alive[i]) now += s->armor_mod[i];
  }
  s->armor = now;
}

// A hull is alive while it has a core. Used by the fire path, which can kill a
// module without anyone pulling a trigger.
static bool any_core_alive(const hf_ship *s) {
  // Same rule as the damage path: the bridge is what has to be alive, and a
  // hull that has none falls back to any core at all.
  bool has_bridge = false;
  for (int i = 0; i < s->design->n_mods; i++) {
    if (!(s->design->mods[i].flags & HF_MODF_CORE)) continue;
    if (s->design->mods[i].kind == HF_CELL_BRIDGE) {
      has_bridge = true;
      if (s->alive[i]) return true;
      continue;
    }
    if (!has_bridge && s->alive[i]) {
      // Remembered rather than returned: a bridge further down the list decides.
      // Two passes would be clearer, but this is a hot path.
    }
  }
  if (has_bridge) return false;
  for (int i = 0; i < s->design->n_mods; i++) {
    if (s->alive[i] && (s->design->mods[i].flags & HF_MODF_CORE)) return true;
  }
  return false;
}

static int nearest_alive_module(const hf_ship *s, float lx, float ly, float max_dist) {
  const hf_ship_design *d = s->design;
  int best = -1;
  float best_d2 = max_dist * max_dist;
  for (int i = 0; i < d->n_mods; i++) {
    if (!s->alive[i]) continue;
    const float dx = d->mods[i].wx - lx;
    const float dy = d->mods[i].wy - ly;
    const float d2 = dx * dx + dy * dy;
    if (d2 < best_d2) {
      best_d2 = d2;
      best = i;
    }
  }
  return best;
}

// Records a module that just died where it stood, so the caller can put sparks
// on the wound and throw the plate that used to be there.
//
// Deliberately not called for a module that is leaving as part of a chunk: that
// module already has a body, and it is the chunk's. This is the other case —
// the hull is still a hull and a piece of it is gone.
static void note_flake(hf_ship *s, hf_hit_result *r, int idx) {
  if (!s->design || idx < 0 || idx >= s->design->n_mods) return;
  if (r->n_flakes >= HF_MAX_FLAKES) return;
  for (int i = 0; i < r->n_flakes; i++) {
    if (r->flakes[i].mod == idx) return;
  }
  const hf_module *m = &s->design->mods[idx];
  hf_flake *f = &r->flakes[r->n_flakes++];
  f->mod = (uint8_t)idx;
  f->kind = m->kind;
  f->local_x = m->wx;
  f->local_y = m->wy;
  f->px = m->px;
  f->py = m->py;
  f->pw = m->pw;
  f->ph = m->ph;
}

// Splash: everything adjacent to the impact loses a share. Without this a hull
// loses one neat cell per hit and the damage never looks like damage.
//
// Neighbours that survive are marked with a hit too, thrown outward from the
// impact, so a plate next to a blast chars on the side the blast came from.
static int splash_neighbours(hf_ship *s, int idx, float amount, hf_hit_result *r) {
  const hf_ship_design *d = s->design;
  int killed = 0;
  const int share = (int)(amount * 0.35f);
  if (share <= 0) return 0;
  const hf_module *src = &d->mods[idx];
  for (int k = 0; k < 8; k++) {
    const uint8_t nb = d->mods[idx].nbr[k];
    if (nb == HF_MOD_NONE || !s->alive[nb]) continue;
    const hf_module *n = &d->mods[nb];
    const float fx = n->wx - src->wx, fy = n->wy - src->wy;
    if (s->hp[nb] <= share) {
      s->hp[nb] = 0;
      s->alive[nb] = 0;
      // Counting the kill is not enough: n_alive drives the hull percentage
      // on the HUD, and leaving it untouched made a ship that had just lost a
      // module to splash report itself as undamaged.
      s->n_alive--;
      killed++;
      note_flake(s, r, nb);
    } else {
      s->hp[nb] = (uint8_t)(s->hp[nb] - share);
      if (note_module_hit(s, nb, fx, fy) && hf_ship_module_tier(s, nb) >= HF_DMG_CRITICAL) r->mods_critical++;
    }
  }
  return killed;
}

// A magazine, a reactor, or a hull that has finished coming apart: modules
// inside the radius lose most of what they have, and anything fragile simply
// goes. A magazine caught in the blast detonates in the same call, which is
// the point of the whole mechanic — one round into the right rack takes a
// section, and on a small hull the section is the ship.
#define HF_DETON_RADIUS 2.0f
#define HF_DETON_MAX_CHAIN 6

static int detonate(hf_ship *s, hf_hit_result *r, int src, float radius, float power_mul) {
  const hf_ship_design *d = s->design;
  long total = 0;
  for (int i = 0; i < d->n_mods; i++) total += d->mods[i].hp_max;
  const float avg = (d->n_mods > 0) ? (float)total / (float)d->n_mods : 6.0f;
  const float power = avg * 2.0f * power_mul;

  uint8_t queued[HF_MOD_MAX];
  memset(queued, 0, sizeof queued);
  int queue[HF_MAX_DETONATIONS * 4];
  int head = 0, tail = 0;
  int killed = 0;

  queued[src] = 1;
  queue[tail++] = src;

  while (head < tail && r->n_detonations < HF_MAX_DETONATIONS && head < HF_DETON_MAX_CHAIN) {
    const int cur = queue[head++];
    const hf_module *cm = &d->mods[cur];

    // Report where it went off, in world space, so the caller can light it and
    // push a shockwave through it rather than puffing at the aim point.
    {
      const float cr = cosf(s->rot), sr = sinf(s->rot);
      hf_detonation *det = &r->detonations[r->n_detonations++];
      det->x = s->x + cm->wx * cr - cm->wy * sr;
      det->y = s->y + cm->wx * sr + cm->wy * cr;
      det->r = radius * d->cell * 1.5f;
    }

    for (int j = 0; j < d->n_mods; j++) {
      if (!s->alive[j]) continue;
      const hf_module *m = &d->mods[j];
      const float dx = (float)(m->gx - cm->gx), dy = (float)(m->gy - cm->gy);
      const float dist = sqrtf(dx * dx + dy * dy);
      if (dist > radius) continue;
      const float dmg = power * (1.0f - dist / radius);
      if (dmg <= 0.0f) continue;

      if ((float)s->hp[j] <= dmg) {
        s->hp[j] = 0;
        s->alive[j] = 0;
        s->n_alive--;
        s->armor_mod[j] = 0.0f;
        killed++;
        note_flake(s, r, j);
        if (m->kind == HF_CELL_MAGAZINE && !queued[j] && tail < (int)(sizeof queue / sizeof queue[0])) {
          queued[j] = 1;
          queue[tail++] = j;
        }
      } else {
        s->hp[j] = (uint8_t)(s->hp[j] - (int)dmg);
        if (note_module_hit(s, j, m->wx - cm->wx, m->wy - cm->wy) && hf_ship_module_tier(s, j) >= HF_DMG_CRITICAL) {
          r->mods_critical++;
        }
      }
    }
  }
  return killed;
}

// Everything outboard of a spar that is no longer there. A spar is the thing
// the wing and the flank plating are bolted to, so the graph is not the whole
// truth: cells diagonally outboard of a dead spar are still connected *to each
// other*, and the flood would happily hold a wing on through them. This is the
// rule the module kind exists for.
// ── fire ─────────────────────────────────────────────────────────────────────
//
// A hull that has been opened up burns, and the fire is a system rather than a
// mood: it eats the module it is in, it crosses into whatever is next to it,
// and it sets off the things that go off. All of it is deterministic — no draw
// from the battle's RNG anywhere below — so a magazine that is burning has a
// known number of seconds left on it and the player can decide what to do about
// that.

// Hit points a second, at full intensity, on something that burns readily.
#define HF_FIRE_DPS 2.6f
// Seconds between spread attempts. A fire that crossed a deck in a tick would
// be a hull that dies the moment it is hit anywhere.
// Neighbour-ignitions a second at full intensity, per burning module. A
// periodic rate rather than a per-tick chance: the first version of this
// accumulated per tick and crossed a whole deck in half a second.
#define HF_FIRE_SPREAD_RATE 0.50f
// Intensity below which a fire is out. Above it, it fades by HF_FIRE_DECAY a
// second, so a hull with nothing left to burn stops smoking on its own.
#define HF_FIRE_MIN 8
// Intensity a fire needs before it can cross into the next module. Kept above
// what a spread *gives* the next module, so a fire runs out of road after a
// section unless something goes off inside it and starts it again.
#define HF_FIRE_SPREAD_MIN 180
#define HF_FIRE_DECAY 20.0f
// Tenths of a second before a burning module of each kind detonates. The
// magazine is the short one on purpose: it is the module worth aiming at, and a
// fuse the player cannot see is a fuse that killed them unfairly.
// In hundredths of a second, so a 60 Hz tick (1.67) is a whole count rather
// than something an int cast rounds away to nothing.
#define HF_COOK_MAGAZINE 220
#define HF_COOK_FUEL 340
#define HF_COOK_REACTOR 460

// How readily a module burns, 0..1. What is in it decides: fuel and magazines
// are the point of the mechanic, armour is a plate of steel with nothing behind
// it, and the frame in between carries the fire along the hull.
static float fire_flammability(uint8_t kind) {
  switch (kind) {
  case HF_CELL_FUEL:
  case HF_CELL_MAGAZINE:
    return 1.0f;
  case HF_CELL_ENGINE:
    return 0.85f;
  case HF_CELL_REACTOR:
    return 0.70f;
  case HF_CELL_HANGAR:
    return 0.65f;
  case HF_CELL_BRIDGE:
    return 0.50f;
  case HF_CELL_SENSOR:
  case HF_CELL_RCS:
    return 0.35f;
  case HF_CELL_STRUCTURE:
  case HF_CELL_WEAPON:
    return 0.32f;
  case HF_CELL_SPAR:
    return 0.22f;
  case HF_CELL_ARMOR:
    return 0.14f;
  case HF_CELL_ARMOR_HEAVY:
    return 0.07f;
  default:
    return 0.30f;
  }
}

static void ignite_module(hf_ship *s, int idx, float strength) {
  if (!s || !s->design || idx < 0 || idx >= s->design->n_mods) return;
  if (!s->alive[idx]) return;
  int v = (int)(strength * 255.0f);
  if (v < HF_FIRE_MIN) v = HF_FIRE_MIN;
  if (v > 255) v = 255;
  // A module already burning hotter does not cool down because something
  // smaller caught beside it.
  if ((int)s->fire[idx] >= v) return;
  if (s->fire[idx] == 0) s->n_fires++;
  s->fire[idx] = (uint8_t)v;
  // Burning metal is blackened metal: the scar pass draws from the hit marks,
  // so a module that catches fire is marked as hit from every side. Without
  // this a burning hull looked untouched until the fire had already eaten it.
  s->dmg_marks[idx] = 0xFF;
  s->dirty = true;
}

float hf_ship_system_health(const hf_ship *s, uint8_t kind) {
  if (!s || !s->design) return 0.0f;
  float sum = 0.0f;
  int n = 0;
  for (int i = 0; i < s->design->n_mods; i++) {
    if (!s->alive[i] || s->design->mods[i].kind != kind) continue;
    const int hp_max = s->design->mods[i].hp_max > 0 ? s->design->mods[i].hp_max : 1;
    sum += (float)s->hp[i] / (float)hp_max;
    n++;
  }
  return n > 0 ? sum / (float)n : 0.0f;
}

float hf_ship_fire_fraction(const hf_ship *s) {
  if (!s || !s->design || s->design->n_mods <= 0) return 0.0f;
  int hottest = 0;
  for (int i = 0; i < s->design->n_mods; i++) {
    if (!s->alive[i]) continue;
    if (s->fire[i] > hottest) hottest = s->fire[i];
  }
  return (float)hottest / 255.0f;
}

// What a fire does to a hull in one tick: it burns what it is in, it crosses to
// the next module when it is hot enough to, it sets off what cooks off, and it
// dies down when there is nothing left to feed it.
static void fire_tick(hf_ship *s, hf_hit_result *r, float dt) {
  const hf_ship_design *d = s->design;

  // One module at a time takes the burn damage of the whole fire, hottest
  // first. Spreading a rate over every burning module and rounding each one
  // down would let a hull with six fires burn slower than a hull with one.
  if (s->n_fires > 0) {
    int hottest = -1;
    float hot_rate = 0.0f;
    for (int i = 0; i < d->n_mods; i++) {
      if (!s->alive[i] || s->fire[i] == 0) continue;
      const float rate = ((float)s->fire[i] / 255.0f) * fire_flammability(d->mods[i].kind);
      if (rate > hot_rate) {
        hot_rate = rate;
        hottest = i;
      }
    }
    if (hottest >= 0) {
      s->fire_carry += dt * HF_FIRE_DPS * hot_rate;
      while (s->fire_carry >= 1.0f && s->alive[hottest]) {
        s->fire_carry -= 1.0f;
        if (s->hp[hottest] > 0) s->hp[hottest]--;
        if (s->hp[hottest] == 0) {
          const uint8_t kind = d->mods[hottest].kind;
          s->alive[hottest] = 0;
          s->n_alive--;
          s->armor_mod[hottest] = 0.0f;
          s->fire[hottest] = 0;
          s->cook[hottest] = 0;
          s->n_fires--;
          r->mods_destroyed++;
          note_flake(s, r, hottest);
          // Whatever was in it is now loose in the hull: the modules around it
          // catch, and a magazine takes its neighbourhood with it exactly as it
          // would have if a round had done it.
          for (int k = 0; k < 8; k++) {
            const int nb = d->mods[hottest].nbr[k];
            if (nb == HF_MOD_NONE) continue;
            ignite_module(s, nb, 0.30f + 0.30f * fire_flammability(kind));
          }
          if (kind == HF_CELL_MAGAZINE) r->mods_destroyed += detonate(s, r, hottest, HF_DETON_RADIUS, 1.0f);
          else r->mods_destroyed += splash_neighbours(s, hottest, 12.0f, r);
          s->dirty = true;
        }
      }
      if (s->fire_carry > 4.0f) s->fire_carry = 4.0f;
    } else {
      s->fire_carry = 0.0f;
    }
  }

  // Cook-off. A fuse rather than a roll: the player who puts a burst into a
  // magazine is owed the two seconds of warning that lets them back off.
  for (int i = 0; i < d->n_mods; i++) {
    if (!s->alive[i] || s->fire[i] == 0) continue;
    int limit = 0;
    switch (d->mods[i].kind) {
    case HF_CELL_MAGAZINE:
      limit = HF_COOK_MAGAZINE;
      break;
    case HF_CELL_FUEL:
      limit = HF_COOK_FUEL;
      break;
    case HF_CELL_REACTOR:
      limit = HF_COOK_REACTOR;
      break;
    default:
      continue;
    }
    const float intensity = (float)s->fire[i] / 255.0f;
    int c = s->cook[i] + (int)(dt * 100.0f * (0.35f + 0.65f * intensity));
    if (c >= limit) {
      s->cook[i] = 0;
      s->fire[i] = 0;
      s->n_fires--;
      s->alive[i] = 0;
      s->n_alive--;
      s->armor_mod[i] = 0.0f;
      r->mods_destroyed++;
      note_flake(s, r, i);
      const float radius = (d->mods[i].kind == HF_CELL_REACTOR) ? HF_DETON_RADIUS * 1.3f : HF_DETON_RADIUS;
      r->mods_destroyed += detonate(s, r, i, radius, d->mods[i].kind == HF_CELL_REACTOR ? 1.5f : 1.0f);
      for (int k = 0; k < 8; k++) {
        const int nb = d->mods[i].nbr[k];
        if (nb == HF_MOD_NONE) continue;
        ignite_module(s, nb, 0.55f + 0.35f * fire_flammability(d->mods[nb].kind));
      }
      s->dirty = true;
    } else {
      s->cook[i] = (uint8_t)c;
    }
  }

  // Spread, on a period rather than per tick. Each fire that is still going
  // takes the most flammable thing next to it — not a random neighbour, because
  // a fire that goes anywhere is weather and a fire that goes into the fuel is
  // a mechanic.
  if (s->n_fires > 0) {
    for (int i = 0; i < d->n_mods; i++) {
      // Only a fire that is properly going crosses. At a lower bar than this
      // every ignition propagated and one hit eventually ate the whole hull
      // with nobody shooting it — measured, a single magazine fire reached
      // twenty-four modules and was still growing.
      if (!s->alive[i] || s->fire[i] < HF_FIRE_SPREAD_MIN) continue;
      int best = -1;
      float best_f = -1.0f;
      for (int k = 0; k < 8; k++) {
        const int nb = d->mods[i].nbr[k];
        if (nb == HF_MOD_NONE || !s->alive[nb] || s->fire[nb] > 0) continue;
        const float f = fire_flammability(d->mods[nb].kind);
        if (f > best_f) {
          best_f = f;
          best = nb;
        }
      }
      if (best >= 0) {
        // A chance in time rather than a coin: at 64 intensity a neighbour
        // catches about a third of the time per period, at full intensity
        // almost always, and the accumulator makes it independent of the tick
        // rate.
        s->spread_acc += dt * HF_FIRE_SPREAD_RATE * (0.35f + 0.65f * ((float)s->fire[i] / 255.0f));
        if (s->spread_acc >= 1.0f) {
          s->spread_acc -= 1.0f;
          // Below the spreading threshold by construction, so a fire that
          // crossed is a fire that is burning and not a fire that is growing:
          // what makes it spread again is a detonation, which is the mechanic.
          ignite_module(s, best, 0.22f + 0.28f * best_f);
          // Heat is transferred, not created: the fire that lit it is smaller
          // for having done so. Without this the count of fires only ever went
          // up, and a burning hull was a hull that was going to die whatever
          // anyone did about it.
          s->fire[i] = (uint8_t)((float)s->fire[i] * 0.72f);
        }
      }
    }
    if (s->spread_acc > 1.0f) s->spread_acc = 1.0f;
  }

  // And it dies down. A hull with nothing left to burn stops burning, which is
  // what keeps a fire a phase of a fight rather than a permanent state.
  //
  // Subtracted in whole points from a carry, because 20 a second at 60 Hz is a
  // third of a point a tick and an int cast rounds that to nothing: the first
  // version of this left six modules burning for the rest of the battle,
  // forever, having gone out some time around the heat death of the universe.
  s->decay_carry += dt * HF_FIRE_DECAY;
  {
    const int steps = (int)s->decay_carry;
    if (steps > 0) {
      s->decay_carry -= (float)steps;
      for (int i = 0; i < d->n_mods; i++) {
        if (s->fire[i] == 0) continue;
        const int left = (int)s->fire[i] - steps;
        if (left <= HF_FIRE_MIN) {
          s->fire[i] = 0;
          s->cook[i] = 0;
          if (s->n_fires > 0) s->n_fires--;
          s->dirty = true;
        } else {
          s->fire[i] = (uint8_t)left;
        }
      }
    }
  }

  // The hull's mood, for the smoke and for anything that reads it: the worst of
  // the structural fire and the fires themselves.
  const float fire_frac = hf_ship_fire_fraction(s);
  const float hull_burn = 1.0f - hf_ship_hull_fraction(s);
  const float mood = fmaxf(hull_burn, fire_frac);
  s->burn = (mood < 0.34f) ? 0.0f : mood;
  s->burn_from = -1;
  {
    int hottest = -1;
    uint8_t best = 0;
    for (int i = 0; i < d->n_mods; i++) {
      if (s->alive[i] && s->fire[i] > best) {
        best = s->fire[i];
        hottest = i;
      }
    }
    if (hottest >= 0) s->burn_from = hottest;
  }
}

static void force_outboard_of_dead_spars(const hf_ship *s, uint8_t *forced) {
  const hf_ship_design *d = s->design;
  const float center = ((float)d->gw - 1.0f) * 0.5f;
  memset(forced, 0, HF_MOD_MAX);
  for (int i = 0; i < d->n_mods; i++) {
    if (s->alive[i] || d->mods[i].kind != HF_CELL_SPAR) continue;
    const hf_module *sp = &d->mods[i];
    const float spar_off = fabsf((float)sp->gx - center);
    for (int j = 0; j < d->n_mods; j++) {
      if (!s->alive[j]) continue;
      const hf_module *m = &d->mods[j];
      // Same rib, further out from the spine than the spar was. A spar on the
      // centre line therefore sheds the whole rib, and a wing-root spar sheds
      // the wing outboard of it.
      if (m->gy != sp->gy) continue;
      if (fabsf((float)m->gx - center) <= spar_off) continue;
      forced[j] = 1;
    }
  }
}

// A hull that has lost its structure does not come apart plate by plate: the
// frame goes, and everything it was carrying becomes sections in the same
// instant. Magazines aboard go up with it, which is what makes the last second
// of a capital ship worth watching.
// The frame lets go: every load-bearing module goes at once, and whatever was
// still loaded goes off with it. What is left is contents with nothing holding
// them together, which is what the chunk pass then cuts into pieces.
//
// Shared, and that is the point of it being a function: this used to happen only
// on the fuse, which is the *large* hull's way of dying. A fighter or a frigate
// has no fuse and died outright, and with no living core the flood had no anchor
// at all — so every surviving module counted as cut off and the whole hull flew
// off as one lump. That is the destruction problem the player reported on the
// small classes: not a lack of damage, a lack of *pieces*.
static void wreck_shed_structure(hf_ship *s, hf_hit_result *r) {
  const hf_ship_design *d = s->design;

  for (int i = 0; i < d->n_mods; i++) {
    if (!s->alive[i]) continue;
    const uint8_t k = d->mods[i].kind;
    if (k == HF_CELL_SPAR || k == HF_CELL_STRUCTURE || k == HF_CELL_ARMOR || k == HF_CELL_ARMOR_HEAVY) {
      s->alive[i] = 0;
      s->n_alive--;
    }
  }

  int blown = 0;
  for (int i = 0; i < d->n_mods && blown < 4; i++) {
    if (!s->alive[i] || d->mods[i].kind != HF_CELL_MAGAZINE) continue;
    s->alive[i] = 0;
    s->n_alive--;
    r->mods_destroyed += 1 + detonate(s, r, i, HF_DETON_RADIUS, 1.0f);
    blown++;
  }
}

static void break_up(hf_ship *s, hf_hit_result *r) {
  const hf_ship_design *d = s->design;

  wreck_shed_structure(s, r);

  // What is left has nothing holding it to anything, so the ordinary chunk
  // pass turns it into the pieces that fly off. The cores are reported with
  // them: a reactor that is coming apart is the centre of the explosion, not
  // an island left floating in the middle of it.
  collect_chunks(s, r, NULL);

  // HF_DBG_BREAKUP is a bench hook, not a feature: a hull that comes apart into
  // one piece looks exactly like a hull that came apart properly until someone
  // counts, and there is nowhere else to count from.
  if (getenv("HF_DBG_BREAKUP")) {
    fprintf(stderr, "breakup: %d chunk(s) from %d living module(s), sprite %dx%d\n", r->n_chunks, s->n_alive,
            d->sprite_w, d->sprite_h);
    for (int c = 0; c < r->n_chunks; c++) {
      fprintf(stderr, "  chunk %d: %d mods, box %dx%d at %d,%d\n", c, r->chunks[c].n_mods, r->chunks[c].pw,
              r->chunks[c].ph, r->chunks[c].px, r->chunks[c].py);
    }
  }

  bool any_core = false;
  for (int i = 0; i < d->n_mods; i++) {
    if (!s->alive[i] || !(d->mods[i].flags & HF_MODF_CORE)) continue;
    s->alive[i] = 0;
    s->n_alive--;
    any_core = true;
  }
  // How the ship died decides what the player sees, and it used to be the same
  // event either way: a hull whose spine failed and a hull whose reactor went
  // off both ended in one blast at the centre, which is why the user reported
  // that sometimes an enemy splits apart with sparks and drifts out of the
  // fight and sometimes explodes, as if it were a coin toss. It is not a coin
  // toss — it is the cause — so the two are drawn differently now.
  const bool blew_up = (s->breaking == HF_CATA_DETONATION);
  if (any_core && blew_up) {
    // The reactor is not left behind as an island: it goes off, at the middle
    // of the ship, as the last thing the hull does.
    if (r->n_detonations < HF_MAX_DETONATIONS) {
      hf_detonation *det = &r->detonations[r->n_detonations++];
      det->x = s->x;
      det->y = s->y;
      det->r = s->design->length * 0.85f;
    }
    // And it is a *big* ship going up, so it goes up more than once. The radius
    // of a blast already scaled with the hull; the number of them did not, and
    // that is the half of "the explosion does not match the size of the ship"
    // that a single fireball cannot fix. One secondary per dozen modules, up to
    // what the record holds, thrown around the hull's own length.
    const int secondaries = d->n_mods / 12;
    for (int i = 0; i < secondaries && r->n_detonations < HF_MAX_DETONATIONS; i++) {
      const int mod = (i * 7 + 3) % d->n_mods;
      const float cr = cosf(s->rot), sr = sinf(s->rot);
      hf_detonation *det = &r->detonations[r->n_detonations++];
      det->x = s->x + d->mods[mod].wx * cr - d->mods[mod].wy * sr;
      det->y = s->y + d->mods[mod].wx * sr + d->mods[mod].wy * cr;
      det->r = s->design->length * (0.30f + 0.10f * (float)(i % 3));
    }
  } else if (any_core) {
    // Structural death: the hull has nothing holding it together and it comes
    // apart where it stands. A small flash at the break, no fireball — what the
    // player is meant to see is the ship separating and drifting, with the
    // pieces still lit by their own fires.
    if (r->n_detonations < HF_MAX_DETONATIONS) {
      hf_detonation *det = &r->detonations[r->n_detonations++];
      det->x = s->x;
      det->y = s->y;
      det->r = s->design->length * 0.22f;
    }
  }

  s->destroyed = true;
  s->burn = 1.0f;
  r->core_lost = true;
  r->catastrophe = HF_CATA_BREAKUP;
  r->any_damage = true;
}

bool hf_ship_hit_test(const hf_ship *s, float wx, float wy, float extra) {
  if (!s->design || s->destroyed) return false;
  float lx, ly;
  if (!hf_ship_world_to_local(s, wx, wy, &lx, &ly)) return false;
  // Slightly tighter than a whole cell, so a round skimming the silhouette
  // edge does not register on the far side.
  return nearest_alive_module(s, lx, ly, s->design->cell * 0.62f + extra) >= 0;
}

hf_hit_result hf_ship_damage(hf_ship *s, SDL_Renderer *ren, float wx, float wy, float amount, float dirx, float diry,
                             hf_rng *rng, uint8_t pen) {
  hf_hit_result r;
  memset(&r, 0, sizeof r);
  r.primary_mod = -1;
  if (!s->design || s->destroyed || amount <= 0.0f) return r;
  PROF_T0();

  s->flash = 1.0f;

  // Shields soak first, then armour mitigates, and only what is left reaches
  // the structure. That ordering is what makes the three bars on the HUD mean
  // three different things.
  if (s->shield > 0.0f) {
    const float absorbed = fminf(s->shield, amount);
    s->shield -= absorbed;
    amount -= absorbed;
    r.damage_done += absorbed;

    // Every hit on the shield pushes regeneration back, and emptying it
    // outright drops the shield for much longer.
    s->shield_hit = 1.0f;
    // Record where it landed, in the hull's frame, so the ripple turns with the
    // ship rather than sliding across it.
    {
      float lx = wx - s->x, ly = wy - s->y;
      const float c = cosf(-s->rot), sn = sinf(-s->rot);
      hf_shield_ripple *rip = &s->ripples[s->ripple_cursor];
      s->ripple_cursor = (uint8_t)((s->ripple_cursor + 1) % HF_SHIELD_RIPPLES);
      rip->lx = lx * c - ly * sn;
      rip->ly = lx * sn + ly * c;
      rip->age = 0.0f;
      // `amount` has already had the absorbed part taken out of it by here, so
      // the ripple is scaled by what the shield actually took, not what is left.
      rip->power = fminf(1.0f, absorbed / 24.0f);
    }
    if (s->shield <= 0.0f) {
      s->shield = 0.0f;
      s->shield_state = HF_SHIELD_BROKEN;
      s->shield_break = 1.0f;
      s->shield_delay = HF_SHIELD_BREAK_DELAY;
    } else {
      s->shield_state = HF_SHIELD_STRESSED;
      s->shield_delay = HF_SHIELD_REGEN_DELAY;
    }
  }
  r.any_damage = true;
  if (amount <= 0.0f) return r;

  float lx, ly;
  if (!hf_ship_world_to_local(s, wx, wy, &lx, &ly)) return r;

  const int idx = nearest_alive_module(s, lx, ly, s->design->cell * 2.0f);
  if (idx < 0) return r;

  // The plating that stops it is the plating it landed on. A plate that has
  // been stripped stays stripped: there is no pool behind it to draw on, which
  // is what makes a flank that has been worked over the flank worth shooting
  // into. A round that arrives where there is no module at all — through a hole
  // — spends nothing and meets nothing.
  if (amount > 0.0f && s->armor_mod[idx] > 0.0f) {
    // Intact plating stops more than it used to. Armour as one pool halved
    // every hit from anywhere, so the ship-wide effect was a broad 50%; now
    // that the plating is local, focused fire strips one plate and then
    // arrives whole, which measured as a much larger jump in lethality than
    // the model change looked like on paper — a bot that used to last the
    // level was dying in the first half-minute. Whole plate stops 62%,
    // stripped plate stops nothing, which is the shape the model was for.
    const float mitigated = fminf(s->armor_mod[idx], amount * HF_ARMOR_MITIGATION);
    s->armor_mod[idx] -= mitigated;
    amount -= mitigated;
    r.damage_done += mitigated;
    hf_ship_refresh_armor(s);
    if (amount <= 0.0f) return r;
  }

  // Where the hit landed, in world space, for whoever draws the burst.
  {
    const hf_module *m = &s->design->mods[idx];
    const float cr = cosf(s->rot), sr = sinf(s->rot);
    r.primary_mod = (int16_t)idx;
    r.primary_x = s->x + m->wx * cr - m->wy * sr;
    r.primary_y = s->y + m->wx * sr + m->wy * cr;
    r.primary_kind = m->kind;
  }

  // Heavy plate can refuse the round outright. This happens before the armour
  // pool is touched, because a round that bounced did not spend itself on the
  // hull — it is still out there, and the caller is told which way it went.
  float pen_mul = 1.0f;
  {
    const hf_module *m = &s->design->mods[idx];
    // Heavy plate refuses a *solid* round. It has nothing to refuse in a bolt of
    // light: there is no angle for it to skate off and no mass for it to turn,
    // so energy skips the whole business and arrives.
    if (m->kind == HF_CELL_ARMOR_HEAVY && pen != HF_PEN_HEAVY && pen != HF_PEN_ENERGY) {
      // The outward normal of the plate, in the hull's frame. The hull is long
      // and thin, so the flank normal dominates: that is what makes a shot
      // into the side of an armoured hull the shot that bounces.
      float nlx = m->wx, nly = m->wy * 0.30f;
      const float nl = sqrtf(nlx * nlx + nly * nly) + 1e-4f;
      nlx /= nl;
      nly /= nl;
      const float cr = cosf(s->rot), sr = sinf(s->rot);
      const float nx = nlx * cr - nly * sr, ny = nlx * sr + nly * cr;

      // 1 head-on, 0 edge-on. A round that arrives square on always bites;
      // one that arrives along the plate is the one that skates off.
      float dn = dirx * nx + diry * ny;
      const float graze = 1.0f - fabsf(dn);
      // Bounded on purpose. A plate that turns away three rounds in four is
      // not armour, it is a wall, and a player whose gun appears not to work
      // concludes the game is broken rather than that they are shooting the
      // wrong part of the ship. Edge on, a light round is refused about half
      // the time; square on, the plate just takes it.
      const float ric_k = (pen == HF_PEN_KINETIC) ? 0.30f : 0.55f;
      const float stop_k = (pen == HF_PEN_KINETIC) ? 0.35f : 1.0f;
      const float ric_chance = graze * ric_k;

      bool ricochet = false, stopped = false;
      if (rng && ric_chance > 0.0f) ricochet = hf_rng_chance(rng, ric_chance);
      if (!ricochet) {
        const float stop_chance = (0.15f + 0.40f * graze) * stop_k;
        if (rng && stop_chance > 0.0f) stopped = hf_rng_chance(rng, stop_chance);
      }

      if (ricochet) {
        // Reflect the round about the plate. `nn` is the outward normal — the
        // one pointing back at whoever fired — so the deflection leaves the
        // hull rather than burrowing into it.
        const float sx_ = (dn > 0.0f) ? -nx : nx;
        const float sy_ = (dn > 0.0f) ? -ny : ny;
        const float d = dirx * sx_ + diry * sy_;
        r.refl_x = dirx - 2.0f * d * sx_;
        r.refl_y = diry - 2.0f * d * sy_;
        const float rl = sqrtf(r.refl_x * r.refl_x + r.refl_y * r.refl_y) + 1e-4f;
        r.refl_x /= rl;
        r.refl_y /= rl;
        r.stopped = HF_STOP_RICOCHET;
        r.marked = true;
        if (note_module_hit(s, idx, lx - m->wx, ly - m->wy)) s->dirty = true;
        if (s->dirty) rebuild_artwork(s, ren);
        r.n_mods_alive = s->n_alive;
        return r;
      }
      if (stopped) {
        r.stopped = HF_STOP_PLATE;
        r.marked = true;
        pen_mul = 0.22f;
        if (note_module_hit(s, idx, lx - m->wx, ly - m->wy)) s->dirty = true;
        if (hf_ship_module_tier(s, idx) >= HF_DMG_CRITICAL) r.mods_critical++;
      }
    }
  }

  const int dmg = (int)(amount * pen_mul);
  if (s->hp[idx] <= dmg) {
    const uint8_t killed_kind = s->design->mods[idx].kind;
    s->hp[idx] = 0;
    s->alive[idx] = 0;
    s->n_alive--;
    r.mods_destroyed = 1;
    note_flake(s, &r, idx);

    // Whatever was inside it is now open to the air: the modules around a
    // wrecked one catch, and how readily depends on what was wrecked.
    for (int k = 0; k < 8; k++) {
      const int nb = s->design->mods[idx].nbr[k];
      if (nb == HF_MOD_NONE) continue;
      ignite_module(s, nb, 0.45f + 0.55f * fire_flammability(killed_kind));
    }

    if (killed_kind == HF_CELL_MAGAZINE) {
      // A magazine does not chip: it takes its neighbourhood with it.
      r.mods_destroyed += detonate(s, &r, idx, HF_DETON_RADIUS, 1.0f);
    } else {
      r.mods_destroyed += splash_neighbours(s, idx, amount, &r);
      if (killed_kind == HF_CELL_REACTOR && s->design->size >= HF_SIZE_CRUISER) {
        // A reactor on a capital does not go quietly either: it takes the
        // engineering section with it, which is the difference between losing
        // a module and losing a ship. Reserved for the classes where losing
        // the reactor is a story rather than the whole fight.
        r.mods_destroyed += detonate(s, &r, idx, HF_DETON_RADIUS * 1.4f, 1.6f);
      }
    }

    // A spar is load-bearing: whatever it was holding goes in the same hit,
    // rather than waiting for the graph to agree on the next one.
    if (killed_kind == HF_CELL_SPAR) {
      uint8_t forced[HF_MOD_MAX];
      force_outboard_of_dead_spars(s, forced);
      collect_chunks(s, &r, forced);
      if (r.n_chunks > 0) s->dirty = true;
    }

    // A ship dies when it has no core left, not when one of them goes. The
    // reactor and the bridge are redundant on purpose: losing either one is a
    // crisis, losing both is the end, and that distinction is what makes
    // aiming at a capital ship's vitals a decision rather than a formality.
    // Who is in command decides it. A hull used to die only when *every* core
    // was gone, which meant a reactor could keep fighting with the bridge gone
    // and the player could shoot half a ship away before it stopped: the user's
    // words were that a ship missing half of itself looks strange. Losing the
    // bridge now ends the fight, and the reactor is what keeps the lights on
    // until it does.
    //
    // A hull with no bridge module at all — some generated hulls have none —
    // falls back to the old rule rather than becoming unkillable.
    bool any_core = false, bridge_alive = false, has_bridge = false;
    for (int i = 0; i < s->design->n_mods; i++) {
      if (!(s->design->mods[i].flags & HF_MODF_CORE)) continue;
      const bool alive = s->alive[i] != 0;
      if (alive) any_core = true;
      if (s->design->mods[i].kind == HF_CELL_BRIDGE) {
        has_bridge = true;
        if (alive) bridge_alive = true;
      }
    }
    const bool command_lost = has_bridge ? !bridge_alive : !any_core;
    // Why it died, recorded where the death happens. A hull that went up with
    // its own reactor or magazine has to be drawn as an explosion and a hull
    // whose frame failed has to be drawn as a hull coming apart — and until
    // this line existed nothing ever set the detonation cause at all, so the
    // two were the same event drawn once.
    if (command_lost) {
      s->breaking = (r.n_detonations > 0) ? HF_CATA_DETONATION : HF_CATA_BREAKUP;
    }
    // A large hull does not vanish when its bridge goes: it stops fighting and
    // comes apart, on the same fuse the loss of its spine lights. That is the
    // difference between a ship being defeated and a ship being deleted, and it
    // is also what keeps the break-up — the thing this game is for — happening
    // when the player aims at the command section instead of at the frame.
    if (command_lost && s->design->size >= HF_SIZE_DESTROYER && !s->destroyed && s->fuse <= 0.0f) {
      s->fuse = HF_BREAK_FUSE;
      r.fuse_lit = true;
      s->destroyed = false;
    } else {
      s->destroyed = command_lost;
    }
    if (s->destroyed) {
      r.core_lost = true;
      if (r.n_detonations < HF_MAX_DETONATIONS) {
        hf_detonation *det = &r.detonations[r.n_detonations++];
        det->x = s->x;
        det->y = s->y;
        det->r = s->design->length * 0.6f;
      }
    }
  } else {
    const int before_hp = s->hp[idx];
    s->hp[idx] = (uint8_t)(s->hp[idx] - dmg);
    r.damage_done += (float)dmg;
    // A module that survives is where the visible-damage model earns its keep.
    if (note_module_hit(s, idx, lx - s->design->mods[idx].wx, ly - s->design->mods[idx].wy)) s->dirty = true;
    if (hf_ship_module_tier(s, idx) >= HF_DMG_CRITICAL) r.mods_critical++;

    // A heavy hit tears a plate off a module that lives through it.
    //
    // "Parts should fall off enemies more often" was the report, and measured, a
    // kill was worth about one and a half destroyed modules: plates only ever
    // came away when the module behind them died, so a hull being chewed apart
    // by a hundred rounds shed almost nothing until it broke up. A hit that
    // takes half a module's remaining hit points now knocks a plate loose as
    // well, which is the piece the player watches tumble away.
    if (dmg * 2 >= before_hp) note_flake(s, &r, idx);

    // A plate torn open far enough catches. The threshold is a share of what
    // the module had left rather than of its maximum, so a module that has
    // already been chewed down goes up on the next solid hit — which is what
    // makes a sustained burst on one section worth more than the same rounds
    // spread across a hull.
    if (amount >= (float)before_hp * 0.35f) {
      ignite_module(s, idx, 0.22f + 0.45f * fire_flammability(s->design->mods[idx].kind));
    }
  }

  // A hull that has lost a third of itself is on fire; it is cheap drama and
  // it tells the player which wrecks are about to come apart.
  s->burn = 1.0f - hf_ship_hull_fraction(s);
  s->burn = s->burn < 0.0f ? 0.0f : (s->burn > 1.0f ? 1.0f : s->burn);
  if (s->burn < 0.34f) s->burn = 0.0f;

  // Enough structure gone and the hull is going, but not yet: the fuse is what
  // makes a ship that is about to come apart something the player can see
  // coming and get clear of.
  //
  // Reserved for the large hulls, and that is a gameplay decision rather than a
  // technical one. Every hull in the game carries a keel of spars, so a rule
  // that read "half the spine is gone" would apply to a twenty-module fighter
  // as readily as to a cruiser — and a fighter that stops being shot and
  // instead detonates on a timer is a different game from the one the balance
  // table was measured on. Below a destroyer, losing the spine just kills it.
  if (s->design->size >= HF_SIZE_DESTROYER) {
    int spars = 0, spars_dead = 0;
    for (int i = 0; i < s->design->n_mods; i++) {
      if (s->design->mods[i].kind != HF_CELL_SPAR) continue;
      spars++;
      if (!s->alive[i]) spars_dead++;
    }
    if (spars >= 2 && spars_dead * 2 >= spars && !s->destroyed && s->fuse <= 0.0f && s->breaking == HF_CATA_NONE) {
      s->breaking = HF_CATA_BREAKUP;
      s->fuse = HF_BREAK_FUSE;
      r.fuse_lit = true;
    }
  }

  // Dead, with no fuse left to run: every class below a destroyer, and anything
  // killed outright whatever its size. It comes apart here, through the same
  // routine the big hulls use when their fuse runs out, so a fighter breaks
  // into pieces instead of flying off whole.
  if (s->destroyed && s->fuse <= 0.0f && s->breaking != HF_CATA_NONE && s->n_alive > 0) {
    wreck_shed_structure(s, &r);
    s->dirty = true;
  }

  if (r.mods_destroyed > 0) {
    s->dirty = true;
    // Plating goes with the plate it was on.
    for (int i = 0; i < s->design->n_mods; i++) {
      if (!s->alive[i]) s->armor_mod[i] = 0.0f;
    }
    hf_ship_refresh_armor(s);
  }
  if (s->dirty) rebuild_artwork(s, ren);

  // Now that the dead are gone from the artwork, whatever is still alive but
  // no longer reachable is exactly what just got cut off.
  if (r.n_chunks == 0) collect_chunks(s, &r, NULL);
  r.n_mods_alive = s->n_alive;

  // The worst living module, so the fire has somewhere to come from.
  s->burn_from = -1;
  {
    float worst = 1.0f;
    for (int i = 0; i < s->design->n_mods; i++) {
      if (!s->alive[i]) continue;
      const int hp_max = s->design->mods[i].hp_max > 0 ? s->design->mods[i].hp_max : 1;
      const float f = (float)s->hp[i] / (float)hp_max;
      if (f < worst) {
        worst = f;
        s->burn_from = i;
      }
    }
  }
#ifdef HF_PROFILE
  hf_prof_hits++;
  PROF_ADD(hf_prof_geometry_us, _pt0);
#endif
  return r;
}

// ── what a damaged hull does on its own ──────────────────────────────────────

// Один язык огня: короткая жизнь, рост и два вложенных сгустка в рендере.
//
// Жизнь в треть секунды и рождение с частотой, а не по одной частице на плиту:
// огонь, который стоит на месте одной неподвижной кляксой, читается как дыра
// другого цвета, поэтому мерцание даёт не частица, а их череда вразнобой.
static void spawn_fire(hf_fx_pool *fx, hf_rng *rng, float x, float y, float cell,
                       float heat) {
  if (!fx) return;
  hf_fx *e = &fx->items[fx->cursor];
  fx->cursor = (fx->cursor + 1) % HF_FX_MAX;
  memset(e, 0, sizeof *e);
  const float spread = cell * 0.22f;
  e->x = x + hf_rng_spread(rng, spread);
  e->y = y + hf_rng_spread(rng, spread);
  e->vx = hf_rng_spread(rng, 3.0f);
  e->vy = hf_rng_spread(rng, 3.0f);
  e->life_max = e->life = hf_rng_range(rng, 0.28f, 0.62f);
  e->size = cell * (0.42f + 0.45f * heat);
  e->growth = cell * 0.30f;
  e->drag = 1.4f;
  e->kind = HF_FX_FIRE;
  e->color = hf_rgba(255, (int)(120.0f + 70.0f * heat), 40, 215);
}

// Огонь в отколотых плитах.
//
// Искры и дуги у сорванной обшивки были и раньше (см. emit_burn ниже), а самого
// огня в дыре не было: дыра оставалась чёрной, и пожар читался только по дыму с
// искрами. Здесь в каждой горящей плите стоит язык огня, и он же ставится в
// мёртвую плиту, которая граничит с горящей, — именно там обшивка сорвана и
// именно туда смотрит игрок.
//
// Частица, а не вшитая в спрайт текстура: обшивка пересобирается только на
// попадание, и вшитый огонь стоял бы неподвижно до следующего попадания.
//
// Ни одного броска по числам боя здесь нет: сколько огня, решает интенсивность
// пожара, а ГПСЧ только разбрасывает уже рождённые частицы.
static void emit_fire(hf_ship *s, hf_fx_pool *fx, hf_rng *rng, float dt) {
  if (s->n_fires == 0 || !fx) return;
  const hf_ship_design *d = s->design;
  float rate = 0.0f;
  for (int i = 0; i < d->n_mods; i++) {
    if (s->fire[i] == 0) continue;
    rate += 1.6f + 4.4f * ((float)s->fire[i] / 255.0f);
  }
  s->fire_emit += dt * rate;
  if (s->fire_emit > 8.0f) s->fire_emit = 8.0f; // a hitch must not empty the pool
  const float cr = cosf(s->rot), sr = sinf(s->rot);
  while (s->fire_emit >= 1.0f) {
    s->fire_emit -= 1.0f;
    // Любая горящая плита, без веса по интенсивности: она уже видна в размере
    // языка, а взвешенный выбор стоил бы второго прохода по модулям.
    int pick = hf_rng_int(rng, 0, s->n_fires - 1);
    int idx = -1;
    for (int i = 0; i < d->n_mods; i++) {
      if (s->fire[i] == 0) continue;
      if (pick-- == 0) {
        idx = i;
        break;
      }
    }
    if (idx < 0) break;
    const hf_module *m = &d->mods[idx];
    const float x = s->x + m->wx * cr - m->wy * sr;
    const float y = s->y + m->wx * sr + m->wy * cr;
    spawn_fire(fx, rng, x, y, d->cell, (float)s->fire[idx] / 255.0f);
  }
}

// Smoke and embers off a hull that is on fire, at a rate rather than per
// frame, so a burning wreck costs particles the way it costs hit points.
static void emit_burn(hf_ship *s, hf_fx_pool *fx, hf_rng *rng, float dt, float rate_mul) {
  if (s->burn <= 0.0f) return;
  s->burn_emit += dt * (2.2f + 5.0f * s->burn) * rate_mul;
  while (s->burn_emit >= 1.0f) {
    s->burn_emit -= 1.0f;
    int idx = s->burn_from;
    if (idx < 0 || !s->alive[idx]) {
      // Pick any living module, deterministically: the fire has to come out of
      // the hull somewhere, and a burning ship with no wound to show is worse
      // than an arbitrary one.
      int n = 0;
      for (int i = 0; i < s->design->n_mods; i++) {
        if (s->alive[i]) n++;
      }
      if (n == 0) return;
      int pick = hf_rng_int(rng, 0, n - 1);
      for (int i = 0; i < s->design->n_mods; i++) {
        if (!s->alive[i]) continue;
        if (pick-- == 0) {
          idx = i;
          break;
        }
      }
      if (idx < 0) return;
    }
    const hf_module *m = &s->design->mods[idx];
    const float cr = cosf(s->rot), sr = sinf(s->rot);
    const float x = s->x + m->wx * cr - m->wy * sr;
    const float y = s->y + m->wx * sr + m->wy * cr;
    const float size = s->design->cell * (0.5f + 1.1f * s->burn);
    hf_fx_smoke(fx, rng, x, y, 1, 6.0f + 10.0f * s->burn, size);

    // Arcing at the burnt edges.
    //
    // A hole in a hull is a live thing: the bus bars are still energised behind
    // it and the plating that used to cover them is somewhere else, so what is
    // left is a rim of charred metal with current jumping across it. The user
    // asked for exactly this — parts fly off, and where they flew from there
    // should be burnt edges that spark. Smoke alone reads as a fire, and a fire
    // is what a wreck has; sparks read as a ship that is still alive and losing.
    //
    // The arc is placed at a *dead* module that still touches a living one,
    // found by trying a handful of random cells rather than by scanning the
    // hull: this runs several times a second per burning ship, and a full scan
    // of a hundred and fifty modules each time is the kind of cost that only
    // shows up in a big fight.
    if (hf_rng_chance(rng, 0.30f + 0.35f * s->burn)) {
      const hf_ship_design *d = s->design;
      for (int attempt = 0; attempt < 8; attempt++) {
        const int cand = hf_rng_int(rng, 0, d->n_mods - 1);
        if (s->alive[cand]) continue;
        bool touches_living = false;
        for (int k = 0; k < 8 && !touches_living; k++) {
          const uint8_t nb = d->mods[cand].nbr[k];
          if (nb != HF_MOD_NONE && s->alive[nb]) touches_living = true;
        }
        if (!touches_living) continue;
        const hf_module *dm = &d->mods[cand];
        const float ax = s->x + dm->wx * cr - dm->wy * sr;
        const float ay = s->y + dm->wx * sr + dm->wy * cr;
        // A short crackle outward from the hole, in the colour of an arc rather
        // than of burning metal: blue-white, quick, and gone.
        const float dirx = dm->wx, diry = dm->wy;
        const float len = sqrtf(dirx * dirx + diry * diry) + 1e-3f;
        hf_fx_sparks(fx, rng, ax, ay, dirx / len, diry / len, 2 + (int)(4.0f * s->burn), 130.0f,
                     hf_rgba(196, 226, 255, 235));
        // И сам огонь в этой дыре: сорванная плита не просто искрит, она горит.
        spawn_fire(fx, rng, ax, ay, s->design->cell, 0.35f + 0.5f * s->burn);
        break;
      }
    }
    if (hf_rng_chance(rng, 0.45f)) {
      hf_fx *e = &fx->items[fx->cursor];
      fx->cursor = (fx->cursor + 1) % HF_FX_MAX;
      memset(e, 0, sizeof *e);
      e->x = x;
      e->y = y;
      e->vx = hf_rng_spread(rng, 12.0f);
      e->vy = hf_rng_spread(rng, 12.0f);
      e->life_max = e->life = hf_rng_range(rng, 0.5f, 1.3f);
      e->size = hf_rng_range(rng, 1.2f, 2.6f);
      e->growth = -0.3f;
      e->drag = 1.0f;
      e->kind = HF_FX_EMBER;
      e->color = hf_rgba(255, hf_rng_int(rng, 140, 205), 70, 225);
    }
  }
}

float hf_ship_manoeuvre(const hf_ship *s) {
  if (!s || !s->design) return 1.0f;
  const hf_ship_design *d = s->design;
  int total = 0, alive = 0;
  for (int i = 0; i < d->n_mods; i++) {
    if (d->mods[i].kind != HF_CELL_RCS) continue;
    total++;
    if (s->alive[i]) alive++;
  }
  if (total == 0) return 1.0f;
  // Not linear to zero: a hull with one thruster left is a hull that can still
  // be flown, and a ship that stops answering the stick entirely is not a
  // damaged ship, it is a cutscene. Half authority at the last thruster.
  const float f = (float)alive / (float)total;
  return 0.5f + 0.5f * f;
}

hf_hit_result hf_ship_tick(hf_ship *s, SDL_Renderer *ren, hf_fx_pool *fx, hf_rng *rng, float dt) {
  hf_hit_result r;
  memset(&r, 0, sizeof r);
  r.primary_mod = -1;
  if (!s->design || s->destroyed) return r;

  // Fire first: it can take modules, and everything below reads what is left.
  if (s->n_fires > 0) {
    fire_tick(s, &r, dt);
    if (r.mods_destroyed > 0) {
      s->destroyed = !any_core_alive(s);
      if (s->destroyed) {
        r.core_lost = true;
        s->breaking = (r.n_detonations > 0) ? HF_CATA_DETONATION : HF_CATA_BREAKUP;
      }
    }
  }

  // ── structural failure, asked every tick and not only when a hit lands
  //
  // Two reports from the seat, and one rule behind both. A hull ground down to
  // nothing went on flying as an empty grid, because the only path that re-asked
  // whether anything was left alive was the fire one — deaths arrive from fire,
  // from shrapnel, from an arc into the next module along and from somebody
  // else's debris, and four of those never asked. And a hull cut in half went on
  // flying as whichever half still held a core: the other half was already
  // debris, so from the outside the ship had been broken in two and carried on.
  //
  // So: nothing alive is dead, and a hull whose remaining piece is a minority of
  // itself is not a ship any more, it is a fragment. Small hulls die of it at
  // once; a destroyer and up lights the same fuse it lights when its spine goes,
  // because that is the same event seen from a different angle.
  // Only while no fuse is burning. A hull that is already coming apart has its
  // end written: killing it outright the moment its last module goes would take
  // the break-up away from the player mid-countdown, which is the one part of
  // this the whole destruction model exists to show.
  if (!s->destroyed && s->fuse <= 0.0f) {
    if (s->n_alive <= 0) {
      s->destroyed = true;
      s->breaking = (r.n_detonations > 0) ? HF_CATA_DETONATION : HF_CATA_BREAKUP;
      r.core_lost = true;
      s->dirty = true;
    } else if (s->n_alive != s->structural_stamp) {
      s->structural_stamp = s->n_alive;
      uint8_t reachable[HF_MOD_MAX];
      hf_ship_connected(s->design, s->alive, reachable);
      int held = 0;
      for (int i = 0; i < s->design->n_mods; i++) {
        if (reachable[i]) held++;
      }
      // Three fifths. Above it the hull is a ship with a piece missing; below it
      // the piece that is left is the smaller part of a ship that no longer
      // exists. The line is drawn from the report — "you break them in half and
      // they fly on" — and half is comfortably on the wrong side of it.
      if (held * 5 < s->design->n_mods * 3) {
        s->breaking = HF_CATA_BREAKUP;
        if (s->design->size >= HF_SIZE_DESTROYER && s->fuse <= 0.0f) {
          s->fuse = HF_BREAK_FUSE;
        } else {
          // The same ceremony the damage path gives a death. Killing the hull
          // here without it is why the seat reported "no fragments and tiny
          // explosions": the ship stopped existing instead of coming apart, and
          // nothing told the battle where the blast was. A death is a death
          // whichever rule decides it.
          // A small flash, not a fireball. The hull did not go up, it came
          // apart: the blast is reported so the fight sees where it died and the
          // frame shows a short light there, but at a quarter of the radius a
          // detonation gets — a full one would both look like the reactor going
          // off and shove the wreckage across the field, which is the difference
          // the "drifts rather than flies" check measures.
          if (r.n_detonations < HF_MAX_DETONATIONS) {
            hf_detonation *det = &r.detonations[r.n_detonations++];
            det->x = s->x;
            det->y = s->y;
            det->r = s->design->length * 0.25f;
          }
          wreck_shed_structure(s, &r);
          collect_chunks(s, &r, NULL);
          s->destroyed = true;
          r.core_lost = true;
        }
        s->dirty = true;
      }
    }
  }

  if (s->fuse > 0.0f) {
    s->fuse -= dt;
    // While the structure is going the hull burns hard and throws light from
    // every wound. This is the warning, and it is deliberately the loudest
    // thing on the screen for the second it lasts.
    s->burn = 1.0f;
    if (fx) emit_burn(s, fx, rng, dt, 3.0f);
    if (s->fuse <= 0.0f) {
      s->fuse = 0.0f;
      s->breaking = HF_CATA_NONE;
      break_up(s, &r);
      s->dirty = true;
      rebuild_artwork(s, ren);
      r.n_mods_alive = s->n_alive;
      return r;
    }
  } else if (s->burn > 0.0f && fx) {
    // The fire emits at a rate that follows how much of the hull is alight,
    // rather than a fixed plume: a hull with three modules burning is a
    // different picture from one with a single scorched plate.
    emit_fire(s, fx, rng, dt);
    emit_burn(s, fx, rng, dt, 1.0f + 1.6f * hf_ship_fire_fraction(s));
  }

  if (r.mods_destroyed > 0 || s->dirty) {
    rebuild_artwork(s, ren);
    if (r.n_chunks == 0) collect_chunks(s, &r, NULL);
  }
  r.n_mods_alive = s->n_alive;
  return r;
}

// ── test seams ───────────────────────────────────────────────────────────────

void hf_ship_ignite_for_test(hf_ship *s, int idx, float strength) { ignite_module(s, idx, strength); }

// ── elemental rounds, at the point of impact ─────────────────────────────────

static int module_at_world(const hf_ship *s, float wx, float wy) {
  float lx, ly;
  if (!hf_ship_world_to_local(s, wx, wy, &lx, &ly)) return -1;
  return nearest_alive_module(s, lx, ly, s->design->cell * 3.0f);
}

bool hf_ship_ignite_at(hf_ship *s, float wx, float wy, float strength) {
  const int idx = module_at_world(s, wx, wy);
  if (idx < 0) return false;
  ignite_module(s, idx, strength);
  return true;
}

int hf_ship_shrapnel_at(hf_ship *s, SDL_Renderer *ren, float wx, float wy, float amount) {
  const int idx = module_at_world(s, wx, wy);
  if (idx < 0) return 0;
  // The same machinery a magazine going off uses on its neighbours, at a
  // fraction of the strength: fragments are not a blast, they are what a plate
  // throws when it is hit.
  hf_hit_result r;
  memset(&r, 0, sizeof r);
  r.primary_mod = -1;
  const int hit = splash_neighbours(s, idx, amount, &r);
  if (hit > 0) {
    s->dirty = true;
    if (ren) rebuild_artwork(s, ren);
  }
  return hit;
}

int hf_ship_arc_at(hf_ship *s, SDL_Renderer *ren, float wx, float wy, float amount) {
  const int idx = module_at_world(s, wx, wy);
  if (idx < 0) return -1;
  // The next module along the hull from the one that was hit: the arc follows
  // the structure rather than jumping to whatever is nearest in space, so it
  // reads as current running through a ship.
  const hf_module *m = &s->design->mods[idx];
  int best = -1;
  float best_d = 1e9f;
  for (int k = 0; k < 8; k++) {
    const int nb = m->nbr[k];
    if (nb == HF_MOD_NONE || !s->alive[nb]) continue;
    const hf_module *o = &s->design->mods[nb];
    const float d = (float)((o->gx - m->gx) * (o->gx - m->gx) + (o->gy - m->gy) * (o->gy - m->gy));
    if (d < best_d && d > 0.0f) {
      best_d = d;
      best = nb;
    }
  }
  if (best < 0) return -1;
  const int dmg = (int)(amount + 0.5f);
  if (s->hp[best] <= dmg) {
    s->hp[best] = 0;
    s->alive[best] = 0;
    s->n_alive--;
    s->armor_mod[best] = 0.0f;
    hf_ship_refresh_armor(s);
    s->dirty = true;
    if (ren) rebuild_artwork(s, ren);
  } else {
    s->hp[best] = (uint8_t)(s->hp[best] - dmg);
    if (note_module_hit(s, best, m->wx - s->design->mods[best].wx, m->wy - s->design->mods[best].wy)) s->dirty = true;
  }
  return best;
}

// Test seam: kill one module and rebuild the artwork, with none of the damage
// model in the way.
//
// The skin test has to look at exactly one hole, and every route through the
// damage model brings a splash with it — a hit big enough to kill a plate kills
// its neighbours too, which is right in a fight and useless in a measurement.
// Same reason hf_battle_configure_enemy_for_test exists.
void hf_ship_kill_module_for_test(hf_ship *s, SDL_Renderer *ren, int idx) {
  if (!s || !s->design || idx < 0 || idx >= s->design->n_mods || !s->alive[idx]) return;
  s->alive[idx] = 0;
  s->armor_mod[idx] = 0.0f;
  hf_ship_refresh_armor(s);
  s->n_alive--;
  s->dirty = true;
  rebuild_artwork(s, ren);
}

void hf_ship_remove_chunks(hf_ship *s, SDL_Renderer *ren, const hf_hit_result *r) {
  if (!r || r->n_chunks == 0) return;
  PROF_T0();
  for (int c = 0; c < r->n_chunks; c++) {
    for (int i = 0; i < r->chunks[c].n_mods; i++) {
      const uint8_t idx = r->chunks[c].mods[i];
      if (!s->alive[idx]) continue;
      s->alive[idx] = 0;
      s->n_alive--;
    }
  }
  s->dirty = true;
  rebuild_artwork(s, ren);
  s->burn = 1.0f - hf_ship_hull_fraction(s);
  if (s->burn < 0.34f) s->burn = 0.0f;
#ifdef HF_PROFILE
  hf_prof_chunks++;
  PROF_ADD(hf_prof_chunk_us, _pt0);
#endif
}
