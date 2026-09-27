// hf_bridge_check.c — exercises the bridge without Godot.
//
// The bridge deliberately knows nothing about Godot: it takes numbers in and
// gives numbers out. That makes it testable on its own, which matters because
// when a port goes wrong the question is always *which side* went wrong. This
// answers it for the C side — it starts a run, steps it, pulls a snapshot and
// dumps a sprite as a PNG, so the pixels Godot will receive can be looked at
// before Godot is involved at all.
//
//   make check
//
// setenv is POSIX and this is a strict C11 build, so the feature-test macro has
// to come before any header is pulled in — the harness pins the test hull the
// way the game reads it, and a declaration that arrives implicitly is a warning
// here and a link error on the next platform.
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <math.h>
#include <sys/stat.h>

#include "engine/png.h"
#include "engine/snd.h"
#include "hf_bridge.h"

// FNV-1a. Any hash would do; this one has no state, no allocation and no
// library, which is what a check that runs on every build wants.
static uint64_t fnv1a(const void *data, size_t n, uint64_t h) {
  const uint8_t *p = (const uint8_t *)data;
  for (size_t i = 0; i < n; i++) {
    h ^= p[i];
    h *= 1099511628211ull;
  }
  return h;
}

// One fresh run of `ticks` ticks, leaving the hash of each tick's snapshot in
// `out`. Returns the number of ticks hashed, or -1 if the run would not start.
static int run_hashed(uint64_t seed, const char *bot, int ticks, uint64_t *out, float *f32, int32_t *i32) {
  // Not on the stack. The bridge owns a whole battle: five hundred hulls, their
  // artwork and their damage, several megabytes of it, and a frame that size in
  // a harness that is called twice in a row is a segfault rather than a
  // measurement. Static because these runs are sequential.
  static hf_bridge hb;
  if (!hf_bridge_start(&hb, seed, bot, 800, 600)) return -1;
  for (int t = 0; t < ticks; t++) {
    hf_bridge_step(&hb, HF_TICK_DT);
    const int nf = hf_bridge_snapshot(&hb, f32, HF_SNAP_FLOAT_CAP, i32, HF_SNAP_INT_CAP);
    uint64_t h = 1469598103934665603ull;
    h = fnv1a(f32, (size_t)nf * sizeof(float), h);
    h = fnv1a(i32, (size_t)hb.i32_n * sizeof(int32_t), h);
    out[t] = h;
  }
  hf_bridge_stop(&hb);
  return ticks;
}

static uint8_t *read_whole_sprite(hf_bridge *br, int handle, int *w, int *h) {
  int32_t meta[4];
  if (!hf_bridge_sprite_meta(br, handle, meta) || meta[0] <= 0) return NULL;
  *w = meta[0];
  *h = meta[1];
  uint8_t *px = malloc((size_t)(*w) * (*h) * 4);
  if (!px) return NULL;
  if (!hf_bridge_sprite_pixels(br, handle, px)) {
    free(px);
    return NULL;
  }
  return px;
}

// ── the break fuse ───────────────────────────────────────────────────────────
//
// A hull whose structure has failed burns for HF_BREAK_FUSE before it comes
// apart, and that second is the entire warning the player gets. Until the field
// crossed the bridge the renderer could not tell it from a hull that was merely
// on fire: the damage code pins `burn` at 1 for the whole fuse, so both states
// arrived as the same warm tint.
//
// The field is a fraction of the fuse, so 0..1 is the whole legal range and the
// three ways of getting it wrong all land outside that range: sending seconds
// through undivided, bumping the stride without writing the field, and reading
// the record one float late. A range check alone is not enough, though — a
// column of zeros is perfectly in range and tells the renderer nothing — so the
// snapshot is also read back against the live simulation on every tick: how many
// hulls are on a fuse, and the highest fuse among them. A field that is missing,
// stuck at one value or taken from the wrong hull fails that instead.
typedef struct {
  int bad;        // a record out of range, or a lit hull that is not burning
  int mismatched; // ticks where the snapshot and the simulation disagreed
  int lit_ticks;  // ticks carrying at least one lit hull
  int episodes;   // runs of consecutive such ticks
  int was_lit;    // the previous tick carried one
  int first_tick; // when the first one started, -1 for none
  int first_size; // and the class of the hull that was breaking
  float max_fuse, min_fuse;
} fuse_stats;

// Reads one tick. `f32` and `i32` are the snapshot the caller has just taken.
static void fuse_tick(hf_bridge *br, const float *f32, const int32_t *i32, int tick, fuse_stats *st) {
  const int n_ships = (int)f32[HF_SH_N_SHIPS];
  const float *ships = &f32[HF_SNAP_HEADER + HF_SNAP_CAMERA + HF_SNAP_STATS];
  int snap_lit = 0, snap_size = -1;
  float snap_max = 0.0f;
  for (int s = 0; s < n_ships; s++) {
    const float *rec = ships + s * HF_SNAP_SHIP;
    const float fuse = rec[HF_SSH_FUSE];
    if (!(fuse >= 0.0f && fuse <= 1.0f)) {
      st->bad++;
      continue;
    }
    if (fuse <= 0.0f) continue;
    snap_lit++;
    if (fuse > snap_max) {
      snap_max = fuse;
      snap_size = i32[s * HF_SHIP_INT_STRIDE + HF_SSI_SIZE];
    }
    // The fuse is reserved for destroyers and up — see the size gate in
    // hf_ship_damage — so a lit fuse in a fighter's record means this float is
    // being read out of some other record. It is the one cross-field claim the
    // fuse makes, and it is checked against the integer mirror rather than the
    // float record, so a stride slip on either side shows up here.
    if (i32[s * HF_SHIP_INT_STRIDE + HF_SSI_SIZE] < HF_SIZE_DESTROYER) st->bad++;
  }

  // The same question asked of the simulation, which is where the fuse is lit
  // and counted down. The two are compared as sets rather than record by record:
  // the snapshot's ship order is the writer's business, and a check that
  // reproduced it would be a second copy of the rule it is testing.
  int sim_lit = 0;
  float sim_max = 0.0f;
  for (int i = -1; i < HF_ENEMY_MAX; i++) {
    const hf_ship *sh = NULL;
    if (i < 0) {
      if (br->battle.player.destroyed || !br->battle.player.design || !br->battle.player_design.sprite) continue;
      sh = &br->battle.player;
    } else {
      const hf_enemy *e = &br->battle.enemies.items[i];
      if (!e->alive || e->ship.destroyed || !e->ship.design) continue;
      sh = &e->ship;
    }
    if (sh->fuse <= 0.0f) continue;
    sim_lit++;
    const float fuse = sh->fuse / HF_BREAK_FUSE;
    if (fuse > sim_max) sim_max = fuse;
  }
  if (snap_lit != sim_lit) {
    st->mismatched++;
  } else if (snap_max > sim_max + 1e-4f || snap_max < sim_max - 1e-4f) {
    st->mismatched++;
  }

  if (snap_lit == 0) {
    st->was_lit = 0;
    return;
  }
  if (!st->was_lit) {
    st->was_lit = 1;
    st->episodes++;
    if (st->first_tick < 0) {
      st->first_tick = tick;
      st->first_size = snap_size;
    }
  }
  st->lit_ticks++;
  if (snap_max > st->max_fuse) st->max_fuse = snap_max;
  if (snap_max < st->min_fuse) st->min_fuse = snap_max;
}

// Runs one configuration at the size the game itself runs at, and returns 1 when
// a hull reached its fuse in it. The run is the real thing: nothing here poses
// the state, so what comes back is what the game would show.
static int fuse_run(uint64_t seed, const char *bot, float seconds, fuse_stats *st, float *f32, int32_t *i32) {
  memset(st, 0, sizeof *st);
  st->first_tick = -1;
  st->min_fuse = 2.0f;
  static hf_bridge br;
  if (!hf_bridge_start(&br, seed, bot, 1600, 900)) return 0;
  const int ticks = (int)(seconds * HF_TICK_HZ);
  const bool dumping = getenv("HF_DUMP_DAMAGE") && *getenv("HF_DUMP_DAMAGE");
  for (int t = 0; t < ticks; t++) {
    // A dump run keeps the player alive.
    //
    // What the dump is for is *enemy* hulls wearing their own damaged artwork,
    // and its window is two minutes of a fight the player is not obliged to
    // survive — measured, she does not, and a field with no ships in it dumps
    // nothing at all (the reader then reported "-888 hulls carry a wound", which
    // is a reading of uninitialised memory rather than of a fleet). The hull the
    // player flies is not what is being compared, so she is kept in one piece
    // and the comparison gets the field it needs.
    if (dumping) {
      // And the field is staged rather than left to the waves.
      //
      // The dump is about enemy hulls wearing their own damaged artwork, and it
      // is read at the last tick of a two-minute fight. Left to itself that
      // fight is whatever the wave plan produces: measured at seed 7, the player
      // is dead well before the end — and a run that has ended has no field to
      // dump at all, which the reader reported as "-888 hulls carry a wound", a
      // reading of memory rather than of a fleet. So a dump run stops the
      // spawner, stages a handful of hulls at a distance, and keeps the player in
      // one piece: everything the comparison needs and nothing it does not.
      if (t == 60) {
        br.battle.spawn_enabled = false;
        for (int i = 0; i < 6 && i < br.battle.n_designs; i++) {
          const int idx = (i * 3) % br.battle.n_designs;
          hf_battle_spawn_enemy(&br.battle, br.gfx.ren, idx, 320.0f + 60.0f * (float)i);
        }
      }
      hf_ship_heal(&br.battle.player);
    }
    hf_bridge_step(&br, HF_TICK_DT);
    hf_bridge_snapshot(&br, f32, HF_SNAP_FLOAT_CAP, i32, HF_SNAP_INT_CAP);
    fuse_tick(&br, f32, i32, t, st);
  }
  hf_bridge_stop(&br);
  return st->lit_ticks > 0;
}

// ── the breakup, as bodies rather than as a picture ──────────────────────────
//
// A hull coming apart is the only effect in the game built out of rigid bodies,
// which makes it the only one that can be checked as objects: how many there
// are, whether they are inside each other, and how the cloud grows. A PNG of
// the wreck answers none of those, and "it looks like debris" is not a
// measurement.
//
// The number that matters most is the separation ratio: the distance between
// two pieces over the distance at which their own artwork would touch. Below 1
// they are drawn on top of each other, and a wreck whose sections are drawn on
// top of each other does not read as a wreck — it reads as the intact ship with
// the contrast turned up, which is exactly what it looks like now.
typedef struct {
  float sep_now;    // worst separation ratio the instant the hull came apart
  float sep_later;  // and worst over the following two seconds
  float radius_now; // how wide the cloud already is at the first sample
  float radius_2s;
  int bad_velocity; // pieces left with no motion of their own at all
  int shed;         // bodies this hull shed over the whole fight
  int overlap_ticks;
  float mean_speed; // how fast the pieces are actually travelling
  float spin;       // and how fast they are turning
  float spread_2s;  // how much wider the cloud got in two seconds
} breakup_report;

static void sample_bodies(const hf_debris_pool *p, float *sep, float *radius) {
  float worst = 1e9f;
  float cx = 0.0f, cy = 0.0f;
  int n = 0;
  for (int i = 0; i < HF_DEBRIS_MAX; i++) {
    if (!p->items[i].alive || false) continue;
    cx += p->items[i].x;
    cy += p->items[i].y;
    n++;
  }
  if (n == 0) {
    *sep = 0.0f;
    *radius = 0.0f;
    return;
  }
  cx /= (float)n;
  cy /= (float)n;

  float far = 0.0f;
  for (int i = 0; i < HF_DEBRIS_MAX; i++) {
    const hf_debris *a = &p->items[i];
    if (!a->alive || false) continue;
    const float dx = a->x - cx, dy = a->y - cy;
    const float d = sqrtf(dx * dx + dy * dy);
    if (d > far) far = d;
    // The piece's own reach: half its artwork's diagonal, which is the radius
    // of the smallest circle that contains it.
    const float ra = a->sprite ? 0.5f * sqrtf((float)(a->sprite->w * a->sprite->w + a->sprite->h * a->sprite->h)) *
                                     a->world_per_px
                               : 1.0f;
    for (int j = i + 1; j < HF_DEBRIS_MAX; j++) {
      const hf_debris *b = &p->items[j];
      if (!b->alive || false) continue;
      const float rb = b->sprite
                           ? 0.5f * sqrtf((float)(b->sprite->w * b->sprite->w + b->sprite->h * b->sprite->h)) *
                                 b->world_per_px
                           : 1.0f;
      const float ex = b->x - a->x, ey = b->y - a->y;
      const float reach = ra + rb;
      if (reach <= 0.0f) continue;
      const float ratio = sqrtf(ex * ex + ey * ey) / reach;
      if (ratio < worst) worst = ratio;
    }
  }
  *sep = worst > 1e8f ? 1.0f : worst;
  *radius = far;
}

// Blows a capital ship apart through the ordinary damage path and watches what
// comes off it. Returns false if no hull came apart, which is itself a failure:
// a test that quietly measures nothing passes for the wrong reason.
static bool breakup_drill(uint64_t seed, int design_idx, breakup_report *out) {
  // Static, and every bridge in this file is: `hf_bridge` carries the sprite
  // table and the damage masks for every hull in the game and is four megabytes
  // — two of them on an eight-megabyte stack is a segfault, and whether the two
  // frames overlap is the compiler's business rather than this file's. It has
  // crashed twice that way, both times after an unrelated edit moved the code.
  static hf_bridge d;
  if (!hf_bridge_start(&d, seed, "duel", 1600, 900)) {
    fprintf(stderr, "drill design %d: the run would not start: %s\n", design_idx, hf_bridge_last_error());
    return false;
  }
  memset(out, 0, sizeof *out);

  hf_enemy *e = hf_battle_spawn_enemy(&d.battle, d.gfx.ren, design_idx, 600.0f);
  if (!e) {
    fprintf(stderr, "drill design %d: no enemy slot (n_designs %d)\n", design_idx, d.battle.n_designs);
    hf_bridge_stop(&d);
    return false;
  }

  // Watched through the design pointer, and neither of the two obvious signals
  // works. `destroyed` is missed because a hull that dies frees its pool slot
  // and the wave system fills a free slot on the same tick, so the next step
  // returns a different ship with a full hull. The debris counter fires far too
  // early: it goes up the first time a *section* is torn off, which for a
  // capital under fire is twenty seconds before the structure goes.
  const hf_ship_design *want = e->ship.design;
  const uint64_t born_before = d.battle.debris.spawned;
  bool broke = false;

  // Hit at a rate a player could plausibly manage, and at the two ends rather
  // than the middle. A reactor sits amidships, and a dead core is a detonation —
  // a different ending that sheds nothing. Walking the aim point through the
  // centre killed the ship the one way that cannot produce a breakup, and the
  // drill spent a whole run measuring the wrong ending.
  for (int t = 0; t < 60 * 90 && !broke; t++) {
    if (e->ship.design == want && t % 8 == 0) {
      // Aimed at a module rather than at a point along the spine, and never at
      // the reactor. A point on the centreline is a point on the reactor of any
      // hull narrow enough, and a dead reactor is a detonation — a different
      // ending that sheds no sections at all. This drill has now reported that
      // a pirate cruiser cannot be killed at all, and that a capital comes apart
      // into nothing, both for that one reason.
      // A cut across the waist, which is the cut the fuse models and the cut a
      // player actually makes.
      //
      // Two earlier patterns were both wrong and both looked like a broken
      // debris system rather than a broken drill. Index order walked into the
      // reactor for some hulls, and a dead reactor is a detonation that sheds
      // nothing. Working inwards from the outermost module chewed the perimeter
      // instead: a hull whose keel is intact keeps every plate reachable, so
      // nothing ever came loose and the drill reported zero bodies for two of
      // its three cases. Neither is what happens in a fight — a ship is sawn in
      // half across the beam, which is why the spine is the thing that fails.
      //
      // So: the outboard-most living module near the reactor's position along
      // the hull, which cuts inwards from both flanks at once.
      int idx = -1;
      {
        const int core = want->core_mod;
        const float cy = core >= 0 ? want->mods[core].wy : 0.0f;
        const float band = want->cell * 3.0f;
        float best = -1.0f;
        for (int k = 0; k < want->n_mods; k++) {
          if (!e->ship.alive[k]) continue;
          if (want->mods[k].flags & HF_MODF_CORE) continue;
          if (fabsf(want->mods[k].wy - cy) > band) continue;
          const float across = fabsf(want->mods[k].wx);
          if (across > best) {
            best = across;
            idx = k;
          }
        }
        // Nothing on the waist band left — a hull cut down to a spine. Finish it
        // wherever there is anything.
        if (idx < 0) {
          for (int k = 0; k < want->n_mods; k++) {
            if (!e->ship.alive[k]) continue;
            if (want->mods[k].flags & HF_MODF_CORE) continue;
            idx = k;
            break;
          }
        }
      }
      if (idx >= 0) {
        const float c = cosf(e->ship.rot), sn = sinf(e->ship.rot);
        const float mx = e->ship.x + want->mods[idx].wx * c - want->mods[idx].wy * sn;
        const float my = e->ship.y + want->mods[idx].wx * sn + want->mods[idx].wy * c;
        hf_ship_damage(&e->ship, d.gfx.ren, mx, my, 150.0f, 0.0f, 0.0f, &d.battle.rng, 3);
      }
    }
    hf_bridge_step(&d, HF_TICK_DT);
    if (e->ship.design != want || e->ship.destroyed) broke = true;
    if (SDL_getenv("HF_CHECK_DRILL") && t % 60 == 0) {
      printf("    drill t=%4d hull %.2f alive %3d/%3d fuse %.2f\n", t, (double)hf_ship_hull_fraction(&e->ship),
             e->ship.n_alive, want->n_mods, (double)e->ship.fuse);
    }
  }
  if (!broke) {
    fprintf(stderr, "drill design %d: still alive after 90s, hull %.2f, %d of %d modules\n", design_idx,
            (double)hf_ship_hull_fraction(&e->ship), e->ship.n_alive, want->n_mods);
    hf_bridge_stop(&d);
    return false;
  }

  // The number that matters, and it is not the count at any one instant.
  //
  // A hull in this game is not intact until the moment it breaks: sections come
  // off it all through the fight, each one as its own connection to the core
  // fails. By the time the structure goes, a capital has usually shed thirty
  // pieces and there is nothing left to shatter — the last tick creates zero new
  // bodies, measured. So the wreck *is* the whole sequence, and a drill that
  // counted bodies on the final tick would report that a hundred-and-five-module
  // capital comes apart into nothing at all.
  out->shed = (int)(d.battle.debris.spawned - born_before);

  // What is wrong with it is not how many pieces there are but what they do to
  // each other. Sampled over the field rather than over one hull's pieces: the
  // slot a piece lands in is recycled when the pool fills, so there is no honest
  // way to ask the pool which hull a body came from, and interpenetration is a
  // property of the picture the player is looking at either way.
  sample_bodies(&d.battle.debris, &out->sep_now, &out->radius_now);

  int bad = 0;
  for (int i = 0; i < HF_DEBRIS_MAX; i++) {
    const hf_debris *b = &d.battle.debris.items[i];
    if (!b->alive) continue;
    // A piece that inherited nothing sits exactly where the hull was and is
    // drawn on top of its neighbours for its whole life.
    if (fabsf(b->vx) + fabsf(b->vy) + fabsf(b->ang_vel) < 1.0f) bad++;
  }
  out->bad_velocity = bad;

  float sep = 1e9f;
  int overlapping = 0;
  for (int t = 0; t < 120; t++) {
    hf_bridge_step(&d, HF_TICK_DT);
    float s = 1.0f, r = 0.0f;
    sample_bodies(&d.battle.debris, &s, &r);
    if (d.battle.debris.live > 1) {
      if (s < sep) sep = s;
      if (s < 1.0f) overlapping++;
    }
    if (t == 119) out->radius_2s = r;
  }
  out->sep_later = sep > 1e8f ? 1.0f : sep;
  out->overlap_ticks = overlapping;

  // How the wreck moves, which is the other half of whether it reads as
  // physical. A section that keeps its parent's velocity and nothing else
  // drifts; one that was thrown tumbles away from the hull that made it.
  {
    float speed = 0.0f, spin = 0.0f;
    int n = 0;
    for (int i = 0; i < HF_DEBRIS_MAX; i++) {
      const hf_debris *b = &d.battle.debris.items[i];
      if (!b->alive) continue;
      speed += sqrtf(b->vx * b->vx + b->vy * b->vy);
      spin += fabsf(b->ang_vel);
      n++;
    }
    out->mean_speed = n ? speed / (float)n : 0.0f;
    out->spin = n ? spin / (float)n : 0.0f;
    out->spread_2s = out->radius_2s - out->radius_now;
  }

  hf_bridge_stop(&d);
  return true;
}
// ── the damage mask ──────────────────────────────────────────────────────────
//
// The mask is one RGBA texel per module grid cell, and the shader finds a
// pixel's cell by arithmetic on constants that live in C. A mask that disagreed
// with the artwork by one cell — or that was keyed to the wrong grid — would
// draw the wound one plate over, which is the kind of wrong that looks like an
// art problem and is not one.
//
// The invariant checked here is the one the shader depends on, and no more: a
// cell the mask records a module in and calls *dead* must be a hole in the
// sprite. That ties the grid to the picture through both numbers the shader
// relies on: HF_SPRITE_MARGIN and HF_PX_PER_CELL.
//
// One-sided on purpose, and two earlier versions were not.
//
// "A live cell has an opaque pixel" is false for perfectly good hulls. A module
// can be entirely covered by another module's plating — a wing over a strut, a
// tower over the spine — and a drawn hull puts its pixels where the drawing put
// them, not where the grid says the module is. Asserting it reported thirty-two
// cells of two hundred and eighty-eight as broken on hulls that were not.
//
// "A cell with no module in it must be empty" is also false, and it took the
// interceptor to show it: fourteen of its forty cells hold no module at all, and
// the artwork still paints across some of them, because a wedge tapers and the
// grid does not. That is not damage and the shader does not touch it — the mask
// is only consulted for cells that have a module in them.
//
// What is left is exactly the case the shader acts on, which is the only
// invariant worth asserting: a cell it will erase must have something to erase.
//
// Returns the number of cells compared, or -1 when there is nothing to compare.
static int mask_check(hf_bridge *br, int handle, int *bad, int *dead, int *alive, int *hidden, int *kind,
                      int *empty) {
  *bad = *dead = *alive = *hidden = *kind = *empty = 0;
  int32_t meta[4];
  if (!hf_bridge_sprite_mask(br, handle, meta, NULL)) return -1;
  // `px_per_cell` arrives negated on a hull that has taken damage — that is how
  // the mask reports "something here has been hit" without a fifth field — and
  // the first version of this read the sign as a size and skipped every wounded
  // hull, which is precisely the set worth checking.
  const int gw = meta[0], gh = meta[1], margin = meta[2];
  const int cell = meta[3] < 0 ? -meta[3] : meta[3];
  if (gw <= 0 || gh <= 0 || cell <= 0) return -1;
  const int need = gw * gh * 4;
  if (need <= 0 || need > HF_MASK_MAX * 4) return -1;

  static uint8_t mask[HF_MASK_MAX * 4];
  if (!hf_bridge_sprite_mask(br, handle, meta, mask)) return -1;
  int w = 0, h = 0;
  uint8_t *px = read_whole_sprite(br, handle, &w, &h);
  if (!px) return -1;

  // How many of the design's own modules the mask records at all. A mask that
  // is missing modules reads as a hull with cells that were never filled in,
  // which is indistinguishable from a hull that is simply full of holes.
  int cells_kind = 0;

  for (int gy = 0; gy < gh; gy++) {
    for (int gx = 0; gx < gw; gx++) {
      const uint8_t *t = &mask[(gy * gw + gx) * 4];
      // A cell no module claimed: the mask has nothing to say about it and the
      // sprite should be empty there. Checked as part of the same pass because
      // an unclaimed cell drawn as solid is a hull that grew a plate.
      const int cx = margin + gx * cell + cell / 2;
      const int cy = margin + gy * cell + cell / 2;
      if (cx < 0 || cy < 0 || cx >= w || cy >= h) {
        // Off the picture, which the grid is allowed to be: a tapering hull does
        // not fill its own bounding box, and the cells past the edge are not
        // cells at all rather than cells that are wrong.
        (*empty)++;
        continue;
      }
      const int a = px[((size_t)cy * (size_t)w + (size_t)cx) * 4u + 3u];
      if (t[0] != 0) cells_kind++;
      if (t[3] > 127) {
        (*alive)++;
        if (a == 0) (*hidden)++;
      } else if (t[0] == 0) {
        // No module was ever here: a tapering wedge leaves most of the grid
        // empty, and an empty cell is not a hole.
        (*empty)++;
      } else {
        (*dead)++;
        // How much of the cell is still painted: 0 is a hole, and anything much
        // above that is a cell the mask calls dead while the artwork still shows
        // plating across it. Sampled on a grid of its own rather than at the
        // centre, because the centre of a module is exactly where a neighbour's
        // paint is most likely to be.
        int opaque = 0, sampled = 0;
        for (int sy = 2; sy < cell; sy += 4) {
          for (int sx = 2; sx < cell; sx += 4) {
            // Bounds first: a hull's sprite is the grid plus a margin, so a cell
            // on the last row can sample past the end of the picture, and the
            // next row's pixels are not this cell's paint. Counting those is how
            // a check reported more bad cells than it had dead ones.
            const int px_x = margin + gx * cell + sx;
            const int px_y = margin + gy * cell + sy;
            if (px_x < margin || px_y < margin || px_x >= w - margin || px_y >= h - margin) continue;
            sampled++;
            if (px[((size_t)px_y * (size_t)w + (size_t)px_x) * 4u + 3u] != 0) opaque++;
          }
        }
        if (sampled > 0 && opaque * 10 > sampled * 3) (*bad)++;
      }
    }
  }
  free(px);
  *kind = cells_kind;
  return gw * gh;
}

// The name of a design, for attributing a mask result to the hull it came from.
static const char *design_name(hf_bridge *br, int idx) {
  if (idx < 0) return NULL;
  const hf_battle *b = &br->battle;
  if (idx >= b->n_designs) return NULL;
  const hf_ship_design *d = &b->designs[idx];
  return d->name;
}

// How many wounded hulls the dump wrote, for main to report. Filled inside the
// run rather than after it: a bridge is not meant to be stepped after the
// harness has finished with it, and doing so produced a ship count of minus
// three hundred out of a stale snapshot, which is how this was found.
static int g_dumped = 0;

// Writes one wounded hull's three inputs as PNGs, for the offline comparison.
static bool dump_surface(const uint8_t *rgba, int w, int h, const char *path) {
  // ABGR8888 is the layout hf_png_save_rgba converts to before it writes, and it
  // is the same four bytes in the same order as the RGBA the bridge hands out,
  // so a row is a memcpy and no pixel is ever converted. SDL_WritePixel does not
  // exist under that name in SDL3, which is what the first attempt at this used.
  SDL_Surface *surf = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ABGR8888);
  if (!surf) return false;
  for (int y = 0; y < h; y++) {
    memcpy((uint8_t *)surf->pixels + (size_t)y * surf->pitch, rgba + (size_t)y * (size_t)w * 4u,
           (size_t)w * 4u);
  }
  const bool ok = hf_png_save_rgba(path, surf);
  SDL_DestroySurface(surf);
  return ok;
}

// Wears a hull down a little, at the cells rather than by a fraction, so the
// dump has wounded modules in it.
//
// The field's own damage was not enough for this and the first dump showed why:
// every module the mask recorded was at full health, because a module in this
// game does not get worn down, it dies. So the comparison was being handed hulls
// with holes and no scars, which is the easy half.
//
// Uses hf_ship_damage — the same call the game makes — so what is measured is
// the damage model and not a test drawing on a sprite.
// What `seed_scars` wounded, so the dump can hand the comparison the *clean*
// artwork of the hull it is comparing against.
//
// The snapshot's `HF_SSI_DESIGN` is the enemy's own `design_idx`, and it is not
// the same number: for the hulls seed_scars reaches it comes out negative, the
// clean sprite is looked up at an index that does not exist, and the dump writes
// a `baked` and a `mask` with no `clean` beside them — which the comparison then
// skips in silence, because a dump it cannot use looks exactly like no dump.
static int seed_scars(hf_bridge *br) {
  int hit = 0;
  // Wear a hull down so the dump has a wounded one to compare.
  //
  // The first version of this fired six sixties at the middle of a hull and
  // reported that the model "kills a module rather than wearing it". That was
  // true of *that* gun: sixty damage against a module of fifty is a kill, and a
  // killed module is not a wound — the mask reads health, and a dead module is
  // zero. What the dump needs is plating with hit points left on it, so the
  // damage is now the module's own maximum, applied at the module's own centre,
  // with heavy penetration so that plate does not turn it away: half of it is
  // spent on armour, and what reaches the module leaves it standing and marked.
  for (int s = 0; s < HF_ENEMY_MAX && hit < 4; s++) {
    hf_enemy *e = &br->battle.enemies.items[s];
    if (!e->alive || !e->ship.design || e->ship.n_alive <= 3) continue;
    const hf_ship_design *d = e->ship.design;
    const int before = e->ship.n_alive;
    int worn = 0;
    for (int k = 0; k < d->n_mods && worn < 3; k++) {
      if (!e->ship.alive[k]) continue;
      const hf_module *m = &d->mods[k];
      const float amount = (float)m->hp_max;
      const float cr = cosf(e->ship.rot), sr = sinf(e->ship.rot);
      const float wx = e->ship.x + m->wx * cr - m->wy * sr;
      const float wy = e->ship.y + m->wx * sr + m->wy * cr;
      // Applied until the module is *marked* rather than once, and that is the
      // armour's doing: half a module's own hit points is spent on the plate
      // over it, so one application left every module at full health and the
      // dump had nothing to compare — measured, "92 modules, 0 worn, 92 alive"
      // on every hull in the field. The loop stops the moment the plate is
      // through, so a module is still left standing rather than killed: what a
      // wound is here is hit points spent on a module that is still there.
      for (int attempt = 0; attempt < 4; attempt++) {
        hf_ship_damage(&e->ship, br->gfx.ren, wx, wy, amount * 0.5f, 0.0f, 0.0f, &br->battle.rng, HF_PEN_HEAVY);
        if (!e->ship.alive[k]) break;
        if (d->mods[k].hp > 0 && d->mods[k].hp < d->mods[k].hp_max) {
          worn++;
          break;
        }
      }
    }
    if (getenv("HF_DUMP_TRACE"))
      printf("  dump          '%s' %d modules, %d worn, %d alive\n", d->name ? d->name : "?", d->n_mods, worn,
             e->ship.n_alive);
    (void)before;
    if (worn > 0) hit++;
  }
  return hit;
}

static bool dump_damage(hf_bridge *br, const char *dir, int index, int handle, int design);

static int dump_wounded(hf_bridge *br, const float *f32, const int32_t *i32, const char *dir) {
  // The counts are the first fields of the *header*, at the front of the buffer:
  // `f32[HF_SH_N_SHIPS]`, not `f32[HF_SNAP_HEADER + HF_SH_N_SHIPS]`. The offset
  // was there and it read the camera's y as a ship count — which is a coordinate
  // in the thousands, so the loop walked off the end of the ship section reading
  // handles out of whatever was next, and the reader reported "0 of -888 hulls
  // carry a wound". It appeared to work while the camera happened to sit at a
  // small positive y, which is the worst kind of check: one that passes by luck
  // and cannot say why it failed when the luck runs out.
  int n_ships = (int)f32[HF_SH_N_SHIPS];
  if (n_ships < 0 || n_ships > HF_SNAP_MAX_SHIPS) {
    if (getenv("HF_DUMP_TRACE")) printf("  dump          ship count %d is not a count\n", n_ships);
    n_ships = 0;
  }
  int dumped = 0;
  int hurt = 0;
  for (int s = 0; s < n_ships; s++) {
    int32_t meta[4];
    if (!hf_bridge_sprite_mask(br, i32[s * HF_SHIP_INT_STRIDE + HF_SSI_SPRITE], meta, NULL)) continue;
    if (meta[3] < 0) hurt++;
  }
  if (getenv("HF_DUMP_TRACE")) {
    printf("  dump          %d of %d hulls carry a wound\n", hurt, n_ships);
    // Why the other ones do not. A mask can be missing altogether, present but
    // built for a design the ship is not flying, or built and genuinely
    // untouched — and those are three different problems.
    int no_mask = 0, ok_mask = 0, shown = 0;
    for (int s = 0; s < n_ships; s++) {
      const int handle = i32[s * HF_SHIP_INT_STRIDE + HF_SSI_SPRITE];
      const int design = i32[s * HF_SHIP_INT_STRIDE + HF_SSI_DESIGN];
      const int alive = i32[s * HF_SHIP_INT_STRIDE + HF_SSI_MODS_ALIVE];
      int32_t meta[4];
      if (!hf_bridge_sprite_mask(br, handle, meta, NULL)) {
        no_mask++;
        if (shown < 4 && design >= 0) {
          printf("  dump          ship %d handle %d design %d alive %d: NO MASK\n", s, handle, design, alive);
          shown++;
        }
        continue;
      }
      ok_mask++;
      const int n_mods = (design >= 0 && design < br->battle.n_designs) ? br->battle.designs[design].n_mods : -1;
      if (shown < 4 && alive < n_mods) {
        printf("  dump          ship %d handle %d design %d alive %d/%d mask %dx%d sign %+d\n", s, handle, design,
               alive, n_mods, meta[0], meta[1], meta[3]);
        shown++;
      }
    }
    printf("  dump          handles: %d with a mask, %d without\n", ok_mask, no_mask);
  }
  // The hulls that carry a wound, and the *wound* is what this writes.
  //
  // The condition used to be "this ship has fewer living modules than its design
  // was built with", which is a different thing: a module in this game dies
  // rather than wearing down, so the ships that lost modules are exactly the ones
  // whose remaining modules are at full health, and the ships with scars have
  // lost nothing. Measured on the fixture: `1 of 1 hulls carry a wound` — the
  // trace below counts them — and `0 wounded hull(s) written`. The comparison
  // then had no inputs at all, and `verify.sh` reported the row as a failure
  // whose message was the word "no dumps", because the check had been passing by
  // finding nothing to look at.
  //
  // The mask's sign is what the shader acts on (`meta[3]`, negative for a hull
  // that has been hit), so it is what says whether there is a wound to compare.
  int wounded[8];
  int n_wounded = 0;
  for (int s = 0; s < n_ships; s++) {
    int32_t meta[4];
    const int handle = i32[s * HF_SHIP_INT_STRIDE + HF_SSI_SPRITE];
    if (!hf_bridge_sprite_mask(br, handle, meta, NULL)) continue;
    const int design = i32[s * HF_SHIP_INT_STRIDE + HF_SSI_DESIGN];
    const int n_alive = i32[s * HF_SHIP_INT_STRIDE + HF_SSI_MODS_ALIVE];
    const int n_mods = (design >= 0 && design < br->battle.n_designs) ? br->battle.designs[design].n_mods : -1;
    if (getenv("HF_DUMP_TRACE")) {
      printf("  dump          ship %d design %d: %d of %d modules living, mask %d\n", s, design, n_alive, n_mods,
             (int)meta[3]);
    }
    if (meta[3] >= 0) continue;
    if (n_wounded < (int)(sizeof wounded / sizeof wounded[0])) wounded[n_wounded] = s;
    n_wounded++;
  }
  for (int w = 0; w < n_wounded && dumped < 4; w++) {
    const int s = wounded[w];
    const int handle = i32[s * HF_SHIP_INT_STRIDE + HF_SSI_SPRITE];
    // The design the *snapshot* names, in the numbering `hf_bridge_design_sprite`
    // uses: an index into `battle.designs`, `n_designs` for the player's own
    // design, and -1 for the player. That last one is not "no design" — it is
    // what pulled the clean sprite out of the dump: this hull's ship record has
    // no enemy behind it, so `design_idx` was written as -1, the lookup found
    // nothing, and the dump wrote a `baked` and a `mask` with no `clean` beside
    // them. The comparison skips such a dump in silence, because a dump it cannot
    // use is indistinguishable from no dump — which is exactly how a row that
    // opens with "1 of 1 hulls carry a wound" ends with "0 wounded hull(s)
    // written", and how it stayed that way.
    int design = i32[s * HF_SHIP_INT_STRIDE + HF_SSI_DESIGN];
    if (design < 0) design = br->battle.n_designs;  // the player's own design
    if (dump_damage(br, dir, s, handle, design)) dumped++;
  }
  return dumped;
}

static bool dump_damage(hf_bridge *br, const char *dir, int index, int handle, int design) {
  int w = 0, h = 0;
  uint8_t *baked = read_whole_sprite(br, handle, &w, &h);
  if (!baked) return false;

  int32_t dmeta[4] = {0, 0, 0, 0};
  uint8_t *clean = NULL;
  int dw = 0, dh = 0;
  if (design >= 0 && hf_bridge_design_sprite(br, design, dmeta, NULL) && dmeta[0] > 0) {
    dw = dmeta[0];
    dh = dmeta[1];
    clean = malloc((size_t)dw * (size_t)dh * 4u);
    if (clean && !hf_bridge_design_sprite(br, design, dmeta, clean)) {
      free(clean);
      clean = NULL;
    }
  }

  static uint8_t mask[HF_MASK_MAX * 4];
  int32_t meta[4];
  int mw = 0, mh = 0;
  if (hf_bridge_sprite_mask(br, handle, meta, mask)) {
    mw = meta[0];
    mh = meta[1];
  }
  if (getenv("HF_DUMP_TRACE")) {
    printf("  dump          write %d: design %d clean %dx%d mask %dx%d baked %dx%d\n", index, design, dw, dh, mw,
           mh, w, h);
  }

  char path[1024];
  snprintf(path, sizeof path, "%s/wreck_%d_baked.png", dir, index);
  bool ok = dump_surface(baked, w, h, path);
  if (clean) {
    snprintf(path, sizeof path, "%s/wreck_%d_clean.png", dir, index);
    ok = dump_surface(clean, dw, dh, path) && ok;
  }
  if (mw > 0) {
    snprintf(path, sizeof path, "%s/wreck_%d_mask.png", dir, index);
    ok = dump_surface(mask, mw, mh, path) && ok;
  }

  // The numbers the comparison needs that are not in a picture: the cell size
  // and the border, which are C's own constants, and the design index.
  snprintf(path, sizeof path, "%s/wreck_%d.txt", dir, index);
  FILE *fh = fopen(path, "w");
  if (fh) {
    fprintf(fh, "# sprite and mask geometry, as the shader is given them\n");
    fprintf(fh, "sprite %d %d\n", w, h);
    fprintf(fh, "clean %d %d\n", dw, dh);
    fprintf(fh, "mask %d %d\n", mw, mh);
    fprintf(fh, "margin %d\n", HF_SPRITE_MARGIN);
    fprintf(fh, "cell %d\n", HF_PX_PER_CELL);
    fprintf(fh, "design %d\n", design);
    fclose(fh);
  } else {
    ok = false;
  }

  free(baked);
  free(clean);
  return ok;
}

int main(int argc, char **argv) {
  const uint64_t seed = argc > 1 ? strtoull(argv[1], NULL, 10) : 7;
  const float seconds = argc > 2 ? strtof(argv[2], NULL) : 20.0f;
  const char *bot = argc > 3 ? argv[3] : "duel";

  // A tick to print the enemy roster at, for lining a measurement up against a
  // screenshot of the same seed and tick. Zero means never. A second number
  // repeats it, so a cluster can be watched forming rather than only found.
  const int roster_at = argc > 4 ? (int)strtol(argv[4], NULL, 10) : 0;
  const int roster_every = argc > 5 ? (int)strtol(argv[5], NULL, 10) : 0;

  // One hull for the whole run, for the measurements that are about a hull. See
  // pick_design: the census below is what proves the pin took, because a name
  // that is not in the roster is deliberately a no-op and a silent no-op is a
  // measurement of the wrong ship.
  if (!getenv("HF_TEST_HULL")) setenv("HF_TEST_HULL", "FR-01_MULTI_ROLE", 1);

  static hf_bridge br;
  if (!hf_bridge_start(&br, seed, bot, 1600, 900)) {
    fprintf(stderr, "start failed: %s\n", hf_bridge_last_error());
    return 1;
  }

  static float f32[HF_SNAP_FLOAT_CAP];
  static int32_t i32[HF_SNAP_INT_CAP];

  const int ticks = (int)(seconds * HF_TICK_HZ);
  int last_floats = 0, last_ints = 0;
  int ships = 0, shots = 0, fx = 0, debris = 0;
  int sprites_seen = 0;
  int max_sprite_w = 0, max_sprite_h = 0;
  // Muzzle flashes, tallied across the run rather than sampled at the end: a
  // flash lives a fraction of a second, so the odds of the final tick happening
  // to be one are exactly the odds of a screenshot test passing by luck.
  int flash_ticks = 0, flash_max = 0, flash_bad = 0;
  int strikes_peak = 0;
  int layout_bad = 0;
  int input_bad = 0;
  int determinism_bad = 0;
  int fuse_bad = 0;
  // The damage mask against the artwork. See mask_check.
  long mask_cells = 0, mask_bad = 0, mask_dead = 0, mask_alive = 0, mask_hidden = 0, mask_empty = 0;
  int mask_handles = 0;
  int mask_shown = 0;
  // The closest two enemies ever came, as a fraction of the distance at which
  // their hulls would just touch. Below 1 they are inside each other, and a pile
  // of overlapping hulls is what a formation bug looks like from the camera: a
  // single smear of plating rather than several ships, which is easy to blame on
  // the renderer and is not one.
  float closest_pair = 1e9f;
  int closest_tick = -1;
  int overlap_ticks = 0;
  int overlap_worst = 0;

  // The census of what actually flew: how many enemies were the pinned hull and
  // how many were anything else of destroyer size or bigger. The pin overrides
  // the level's own size ceiling, so the claim being checked is that it left
  // nothing else in the air at that scale — which is what makes a measurement
  // taken under it a measurement of one hull.
  // What the engines were doing while the bot flew, which is the evidence that
  // the plume has something to draw: the picture is taken from these two numbers
  // now, so a fight in which they never leave zero is a fight with no flames in
  // it at all.
  float drive_peak = 0.0f, steer_peak = 0.0f;
  long drive_lit = 0, steer_lit = 0, drive_n = 0;

  int pin_seen = 0, pin_other = 0;
  bool design_seen[HF_BATTLE_DESIGNS];
  memset(design_seen, 0, sizeof design_seen);

  // How fast the wreckage is flying, sampled every tenth of a second.
  //
  // The report was "остовы врагов слишком быстро летают": a section inherits the
  // whole of its parent's velocity at the moment it comes loose, and an enemy
  // under thrust is doing two hundred units a second when that happens, so the
  // pieces left a kill at the speed of the ship that died and kept it for
  // seconds. A number here is the only way to say whether that is fixed: the
  // pictures look plausible either way.
  double wreck_speed_sum = 0.0;
  long wreck_speed_n = 0;
  float wreck_speed_max = 0.0f;
  // The largest single body of wreckage in the field, in modules. A section is
  // cut into pieces before it launches (hf_debris_spawn_section), so this is the
  // live check on "на тебя летит половина корабля": it must never climb above
  // HF_SECTION_MAX_MODS.
  int wreck_mods_max = 0;

  // What an explosion is made of, counted over the whole run: how many particles
  // of each kind were alive and how big they were. "Убери большие круглые искры,
  // сделай больше небольших" is a statement about a size distribution, and a
  // picture cannot be counted — this can.
  long fx_n[HF_FX_KIND_COUNT];
  double fx_size_sum[HF_FX_KIND_COUNT];
  float fx_size_max[HF_FX_KIND_COUNT];
  for (int k = 0; k < HF_FX_KIND_COUNT; k++) {
    fx_n[k] = 0;
    fx_size_sum[k] = 0.0;
    fx_size_max[k] = 0.0f;
  }

  for (int t = 0; t < ticks; t++) {
    hf_bridge_step(&br, HF_TICK_DT);
    last_floats = hf_bridge_snapshot(&br, f32, HF_SNAP_FLOAT_CAP, i32, HF_SNAP_INT_CAP);
    last_ints = br.i32_n;
    ships = (int)f32[HF_SH_N_SHIPS];
    shots = (int)f32[HF_SH_N_SHOTS];
    fx = (int)f32[HF_SH_N_FX];
    debris = (int)f32[HF_SH_N_DEBRIS];

    // The dump, once, at the last tick the run will take: the field at the end
    // of a long fight is the one with holes in it. See g_dumped.
    if (t > ticks - 60 * 6 && t % 30 == 0) seed_scars(&br);
    // Wounded a few seconds before the end, not at the last tick.
    //
    // A mask belongs to a hull that is wearing its own damaged artwork — the
    // shared pristine sprite of a design cannot carry one, because one grid
    // cannot describe a hundred ships at different states of repair. So a field
    // where nothing has been hit yet has no masks at all, which is what the mask
    // check reported: "no hull carried a module grid in 20s". The wound goes in
    // early enough that the checks below have damaged hulls to look at.
    if (t == ticks - 20) {
      const int wounded = hf_bridge_debug_wound(&br, 0.75f);
      if (getenv("HF_DUMP_TRACE")) printf("  dump          pre-wounded %d hull(s)\n", wounded);
    }
    if (t == ticks - 1) {
      const char *dir = getenv("HF_DUMP_DAMAGE");
      if (dir && *dir) {
        // Wounded in the same tick it is dumped.
        //
        // Seeding scars early and hoping they are still there at the end does
        // not survive contact with the fight: a wounded hull is a hull the
        // player's guns then finish, and the dump then has nothing to compare.
        // The wound and the reading belong together.
        seed_scars(&br);
        // Worn first, then dumped: a module in this game dies rather than
        // wearing down, so a field left to itself has holes and no scars.
        last_floats = hf_bridge_snapshot(&br, f32, HF_SNAP_FLOAT_CAP, i32, HF_SNAP_INT_CAP);
        g_dumped = dump_wounded(&br, f32, i32, dir);
      }
    }

    // The masks, once a second and on a handful of hulls. Every ship wears one
    // and there can be a hundred of them; what is being checked is a
    // relationship between the grid and the picture, and it does not need a
    // hundred samples a frame to be worth something.
    if (t % 20 == 0) {
      const int n_ships = (int)f32[HF_SNAP_HEADER + HF_SH_N_SHIPS];
      // Every ship is asked whether it has a grid, and only a few of those are
      // deep-checked. Stepping by seven was the first version and it missed the
      // one hull in the field that had been wounded — the drill picks the
      // nearest enemy and the pool index is whatever it is, so sampling on a
      // stride is sampling on luck. The shallow question is one call that
      // returns false immediately for a hull at full health.
      for (int s = 0; s < n_ships; s++) {
        const int handle = i32[s * HF_SHIP_INT_STRIDE + HF_SSI_SPRITE];
        int32_t probe[4];
        if (mask_handles >= 6 || !hf_bridge_sprite_mask(&br, handle, probe, NULL)) continue;
        int bad = 0, dead = 0, alive = 0, hidden = 0, kind = 0, empty = 0;
        const int cells = mask_check(&br, handle, &bad, &dead, &alive, &hidden, &kind, &empty);
        if (cells < 0) continue;
        mask_handles++;
        mask_cells += cells;
        mask_bad += bad;
        mask_dead += dead;
        mask_alive += alive;
        mask_hidden += hidden;
        mask_empty += empty;
        // Per hull, because "eighteen per cent of dead cells still have paint"
        // is a statement that has to be attributed: a generated hull and a drawn
        // one reach their artwork by two completely different routes, and a
        // number that only moves on one of them is a bug in that route.
        if (bad > 0 && mask_shown < 8) {
          const int design = i32[s * HF_SHIP_INT_STRIDE + HF_SSI_DESIGN];
          const char *name = design_name(&br, design);
          const float hull = f32[HF_SNAP_HEADER + HF_SNAP_CAMERA + HF_SNAP_STATS + s * HF_SNAP_SHIP +
                                 HF_SSH_HULL_FRAC];
          printf("  mask          tick %d handle %d design %d '%s' hull %.3f: %d bad of %d dead, %d live, "
                 "%d empty\n",
                 t, handle, design, name ? name : "?", hull, bad, dead, alive, empty);
          mask_shown++;
        }
      }
    }

    // Every sixth tick, so the sample is every tenth of a second of the run.
    if (t % 6 == 0) {
      for (int i = 0; i < HF_FX_MAX; i++) {
        const hf_fx *pp = &br.battle.fx.items[i];
        if (pp->life <= 0.0f || pp->kind >= HF_FX_KIND_COUNT) continue;
        fx_n[pp->kind]++;
        fx_size_sum[pp->kind] += (double)pp->size;
        if (pp->size > fx_size_max[pp->kind]) fx_size_max[pp->kind] = pp->size;
      }
      for (int i = 0; i < HF_DEBRIS_MAX; i++) {
        const hf_debris *db = &br.battle.debris.items[i];
        if (!db->alive) continue;
        const float sp = sqrtf(db->vx * db->vx + db->vy * db->vy);
        if (db->n_mods > wreck_mods_max) wreck_mods_max = db->n_mods;
        wreck_speed_sum += (double)sp;
        wreck_speed_n++;
        if (sp > wreck_speed_max) wreck_speed_max = sp;
      }
    }

    // ── and whether any two of them are inside each other ──
    //
    // Hulls are separated by their own length, so the yardstick is the sum of
    // two half-lengths. Anything under that is interpenetration, and the pool is
    // small enough that the quadratic scan is free at 60 Hz for a 20 s run.
    {
      const hf_enemy_pool *pool = &br.battle.enemies;
      int over = 0;
      for (int i = 0; i < HF_ENEMY_MAX; i++) {
        const hf_enemy *a = &pool->items[i];
        if (!a->alive || !a->ship.design) continue;
        for (int j = i + 1; j < HF_ENEMY_MAX; j++) {
          const hf_enemy *c = &pool->items[j];
          if (!c->alive || !c->ship.design) continue;
          const float dx = a->ship.x - c->ship.x, dy = a->ship.y - c->ship.y;
          const float reach = (a->ship.design->length + c->ship.design->length) * 0.5f;
          if (reach <= 0.0f) continue;
          const float ratio = sqrtf(dx * dx + dy * dy) / reach;
          if (ratio < closest_pair) {
            closest_pair = ratio;
            closest_tick = t;
          }
          if (ratio < 0.9f) over++;
        }
      }
      if (over > 0) overlap_ticks++;
      if (over > overlap_worst) overlap_worst = over;
    }

    {
      // The player's, and the best of the enemies': the generic plume pass draws
      // every hull without a mount list from these same two numbers, so a fight
      // where the player burns and the whole opposition coasts would be a fight
      // with half the flames missing — and nothing else would say so.
      float d = br.battle.player.drive, st = fabsf(br.battle.player.steer);
      for (int i = 0; i < HF_ENEMY_MAX; i++) {
        const hf_enemy *e = &br.battle.enemies.items[i];
        if (!e->alive || e->ship.destroyed) continue;
        if (e->ship.drive > d) d = e->ship.drive;
        if (fabsf(e->ship.steer) > st) st = fabsf(e->ship.steer);
      }
      if (d > drive_peak) drive_peak = d;
      if (st > steer_peak) steer_peak = st;
      if (d > 0.05f) drive_lit++;
      if (st > 0.05f) steer_lit++;
      drive_n++;
    }

    // ── which drawings the enemies were ──
    {
      const hf_enemy_pool *pool = &br.battle.enemies;
      for (int i = 0; i < HF_ENEMY_MAX; i++) {
        const hf_enemy *e = &pool->items[i];
        if (!e->alive || !e->ship.design) continue;
        const int di = (int)e->design_idx;
        if (di < 0 || di >= HF_BATTLE_DESIGNS || design_seen[di]) continue;
        design_seen[di] = true;
        const hf_ship_design *d = &br.battle.designs[di];
        if (d->name && strcmp(d->name, "FR-01_MULTI_ROLE") == 0) {
          pin_seen++;
        } else if ((int)d->size >= (int)HF_SIZE_DESTROYER) {
          pin_other++;
        }
      }
    }

    if (roster_at > 0 && t + 1 >= roster_at && (roster_every <= 0 ? t + 1 == roster_at
                                                                 : (t + 1 - roster_at) % roster_every == 0)) {
      const hf_enemy_pool *pool = &br.battle.enemies;
      // How many hulls are piled on the same patch of sky, and where the worst
      // pile is. A count of ships does not say this: sixty ships spread over the
      // field is a battle, and sixty at one point is a rendering bug the renderer
      // did not cause.
      int live = 0, worst = 0;
      float worst_x = 0.0f, worst_y = 0.0f;
      for (int i = 0; i < HF_ENEMY_MAX; i++) {
        const hf_enemy *a = &pool->items[i];
        if (!a->alive || !a->ship.design) continue;
        live++;
        int near = 0;
        for (int j = 0; j < HF_ENEMY_MAX; j++) {
          if (j == i) continue;
          const hf_enemy *c = &pool->items[j];
          if (!c->alive || !c->ship.design) continue;
          const float dx = a->ship.x - c->ship.x, dy = a->ship.y - c->ship.y;
          if (dx * dx + dy * dy < 60.0f * 60.0f) near++;
        }
        if (near > worst) {
          worst = near + 1;
          worst_x = a->ship.x;
          worst_y = a->ship.y;
        }
      }
      printf("  t=%-6d player %7.0f,%7.0f  enemies %3d  worst pile %3d within 60u at %.0f,%.0f\n", t + 1,
             (double)br.battle.player.x, (double)br.battle.player.y, live, worst, (double)worst_x,
             (double)worst_y);
      if (getenv("HF_CHECK_FULL")) {
        for (int i = 0; i < HF_ENEMY_MAX; i++) {
          const hf_enemy *e = &pool->items[i];
          if (!e->alive || !e->ship.design) continue;
          // The guns the hull carries, in firing order. A role's loadout is the
          // answer to "every enemy is the same gun on a different hull", so the
          // dump prints all of them rather than the first.
          char guns[64];
          guns[0] = '\0';
          for (int k = 0; k < e->n_guns && k < 3; k++) {
            const char *nm = e->guns[k] < HF_WPN_COUNT ? HF_WEAPONS[e->guns[k]].short_name : "?";
            snprintf(guns + strlen(guns), sizeof guns - strlen(guns), "%s%s", k ? "+" : "", nm);
          }
          printf("    e%-3d design %2d len %5.1f ai %d guns %-22s (%d) at %8.1f,%8.1f rot %7.1f hull %.2f\n", i,
                 e->design_idx, (double)e->ship.design->length, (int)e->ai,
                 guns, (int)e->n_guns, (double)e->ship.x,
                 (double)e->ship.y, (double)(e->ship.rot * 57.29578f), (double)hf_ship_hull_fraction(&e->ship));
        }
      }
    }

    // ── the aircraft ──
    //
    // Craft are not in the snapshot, so the peak has to be sampled here rather
    // than read off the end of the run: a wing that was up and shot down leaves
    // nothing behind but the counter.
    if (br.battle.strikes.live_enemy > strikes_peak) strikes_peak = br.battle.strikes.live_enemy;

    // ── the flash section ──
    const int n_flash = (int)f32[HF_SH_N_FLASH];
    if (n_flash > 0) flash_ticks++;
    if (n_flash > flash_max) flash_max = n_flash;
    {
      const int at = HF_SNAP_HEADER + HF_SNAP_CAMERA + HF_SNAP_STATS +
                     (int)f32[HF_SH_N_SHIPS] * HF_SNAP_SHIP + shots * HF_SNAP_SHOT;
      for (int k = 0; k < n_flash; k++) {
        const float *r = &f32[at + k * HF_SNAP_FLASH];
        // A flash is on one of the player's own hardpoints, so it is inside the
        // world and near a ship. A record that is not is a stride or offset bug
        // rather than a cosmetic one, and it is the shape of mistake that has
        // already cost this project two afternoons.
        if (!(r[HF_SM_X] > -1e6f && r[HF_SM_X] < 1e6f && r[HF_SM_Y] > -1e6f && r[HF_SM_Y] < 1e6f)) flash_bad++;
        if (!(r[HF_SM_T] > 0.0f && r[HF_SM_T] <= 1.0f)) flash_bad++;
        if (r[HF_SM_SIZE] <= 0.0f || r[HF_SM_SIZE] > 500.0f) flash_bad++;
        // Colour is 0..1 everywhere in a snapshot: the weapon table keeps
        // `int rgb[3]` in 0..255 for the C renderer's sake, and the writer is
        // supposed to divide. Emitting 0..255 does not look broken, because the
        // reader clamps — it looks white. Every muzzle flash in the Godot build
        // was white for exactly that reason, and it was found by eye in a debug
        // dump rather than by anything failing. Hence this.
        if (r[HF_SM_R] < 0.0f || r[HF_SM_R] > 1.0f || r[HF_SM_G] < 0.0f || r[HF_SM_G] > 1.0f ||
            r[HF_SM_B] < 0.0f || r[HF_SM_B] > 1.0f) {
          flash_bad++;
        }
        if (r[HF_SM_R] + r[HF_SM_G] + r[HF_SM_B] <= 0.0f) flash_bad++;
      }
    }

    // ── and the layout itself ──
    //
    // Every section is a running sum of the counts in the header, so the total
    // the writer produced must equal the total the reader's arithmetic predicts.
    // If a section is inserted and one of the two is not updated, this is the
    // line that says so, instead of a misread float somewhere deep in a frame.
    {
      const int n_ships = (int)f32[HF_SH_N_SHIPS];
      const int expect = HF_SNAP_HEADER + HF_SNAP_CAMERA + HF_SNAP_STATS + n_ships * HF_SNAP_SHIP +
                         shots * HF_SNAP_SHOT + n_flash * HF_SNAP_FLASH + fx * HF_SNAP_FX +
                         (int)f32[HF_SH_N_DEBRIS] * HF_SNAP_DEBRIS + (int)f32[HF_SH_N_SHOCKS] * HF_SNAP_SHOCK +
                         (int)f32[HF_SH_N_SHOTFX] * HF_SNAP_SHOTFX + (int)f32[HF_SH_N_DRONES] * HF_SNAP_DRONE +
                         (int)f32[HF_SH_N_LOOT] * HF_SNAP_LOOT + n_ships * HF_SHIELD_RIPPLES * HF_SNAP_RIPPLE +
                         (int)f32[HF_SH_N_STRIKE] * HF_SNAP_STRIKE;
      if (expect != last_floats) layout_bad++;
    }
  }

  // Count the live sprites and find the biggest, which is the one whose
  // readback is most likely to expose a stride bug.
  for (int h = 1; h < HF_SPRITE_MAX; h++) {
    int32_t meta[4];
    if (!hf_bridge_sprite_meta(&br, h, meta)) continue;
    sprites_seen++;
    if (meta[0] > max_sprite_w) max_sprite_w = meta[0];
    if (meta[1] > max_sprite_h) max_sprite_h = meta[1];
  }


  printf("hulkfall bridge check\n");
  printf("  seed          %llu  bot %s  %.0fs\n", (unsigned long long)seed, bot, seconds);
  printf("  snapshot      %d floats, %d ints (caps %d / %d)\n", last_floats, last_ints, HF_SNAP_FLOAT_CAP,
         HF_SNAP_INT_CAP);
  printf("  scene         %d ships, %d shots, %d particles, %d wreck pieces\n", ships, shots, fx, debris);
  // How much wreckage the run produced in total, which is the number that says
  // whether hulls come apart in play at all. The instantaneous count above is
  // taken on one tick and a body lives fifteen seconds, so it says very little.
  printf("  shedding      %llu bodies over %.0fs, %llu sections detached\n",
         (unsigned long long)br.battle.debris.spawned, (double)seconds,
         (unsigned long long)br.battle.chunks_detached);
  {
    static const char *names[HF_FX_KIND_COUNT] = {"SPARK", "SMOKE", "EMBER", "FLASH", "BLOOD", "ICHOR", "FLARE"};
    char line[256];
    int at = 0;
    for (int k = 0; k < HF_FX_KIND_COUNT; k++) {
      if (fx_n[k] == 0) continue;
      at += snprintf(line + at, sizeof line - (size_t)at, "%s%s %ld mean %.1f max %.1f", at ? " | " : "",
                     names[k], fx_n[k], fx_size_sum[k] / (double)fx_n[k], (double)fx_size_max[k]);
      if ((size_t)at >= sizeof line - 48) break;
    }
    printf("  particles     %s\n", line);
  }
  printf("  wreck         mean %.0f u/s over %ld samples, fastest %.0f u/s, largest body %d modules\n",
         wreck_speed_n > 0 ? wreck_speed_sum / (double)wreck_speed_n : 0.0, wreck_speed_n,
         (double)wreck_speed_max, wreck_mods_max);
  // Modules knocked off a hull that is still flying, which is a different event
  // from a section coming loose and the one a player actually watches happen.
  // Zero here means the plates are not flying at all, whatever the code says.
  printf("  plates        %llu knocked off, %llu modules destroyed\n",
         (unsigned long long)br.battle.plates_knocked, (unsigned long long)br.battle.mods_destroyed);
  // Salvage, and the experience it carries. The level is a record of the
  // fighting now rather than a currency: the cards that were bought with one are
  // gone, so there is nothing "owed" and the count is the whole story.
  printf("  loot          %llu dropped, %llu collected, %d on the field; xp %.1f/%.1f level %d\n",
         (unsigned long long)br.battle.loot.dropped, (unsigned long long)br.battle.loot.collected, br.battle.loot.live,
         (double)br.battle.xp, (double)br.battle.xp_next, br.battle.level);
  // ── the aircraft ──
  //
  // A carrier's wing is the one threat with no hull on the field to explain it:
  // craft are not in the snapshot, so a run where they never launch and a run
  // where they launch and are shot down look identical from the outside. The
  // numbers below are the only way to tell, and they are also the measurement
  // for "the carriers raise fighters, they are hard to hit, flak is the answer".
  printf("  aircraft      %llu launched, %llu lost, %d enemy in the air now (peak %d), %llu intercepted\n",
         (unsigned long long)br.battle.strikes.launched, (unsigned long long)br.battle.strikes.lost,
         br.battle.strikes.live_enemy, strikes_peak, (unsigned long long)br.battle.strikes.intercepted);
  // ── where the engine flames go ──
  //
  // The plumes are drawn from the hull's own artwork, not from its design
  // length: the opaque half-width, and the distance aft to the last opaque row.
  // `length` cannot answer either question — a sprite is baked with a margin
  // around the hull, so `length * 0.5` is outside the picture.
  //
  // The placement that was there used `length * 0.46` as the flame's centre,
  // which is inside the hull on every design in the game, and the flame was
  // drawn in the layer *under* the hull. That is the whole of "the ships show no
  // fire out of the back": measured against the same sprite the Godot layer
  // uploads, and measured here so a future change cannot quietly move it back
  // under the paint.
  int plume_bad = 0;
  {
    int measured = 0, inside = 0;
    float worst_margin = 1e9f;
    for (int d = 0; d < br.battle.n_designs && measured < 12; d++) {
      int32_t meta[4];
      if (!hf_bridge_design_sprite(&br, d, meta, NULL)) continue;
      const int w = meta[0], h = meta[1];
      if (w <= 0 || h <= 0) continue;
      uint8_t *px = malloc((size_t)w * (size_t)h * 4);
      if (!px) break;
      if (!hf_bridge_design_sprite(&br, d, meta, px)) {
        free(px);
        continue;
      }
      int max_y = -1;
      for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
          if (px[((size_t)y * (size_t)w + (size_t)x) * 4 + 3] >= 128 && y > max_y) max_y = y;
        }
      }
      free(px);
      if (max_y < 0) continue;

      const float wpp = br.battle.designs[d].world_per_px;
      const float length = br.battle.designs[d].length;
      const float aft = ((float)max_y - (float)(h - 1) * 0.5f) * wpp;
      measured++;
      if (length * 0.46f < aft) inside++;
      const float margin = (aft - length * 0.46f) / (length > 0.0f ? length : 1.0f);
      if (margin < worst_margin) worst_margin = margin;
    }
    if (measured > 0) {
      printf("  plumes        %d of %d designs: the old flame centre (length*0.46) was inside the hull; "
             "the opaque stern is %.3f of a length further aft at worst\n",
             inside, measured, (double)worst_margin);
    }
    if (measured == 0) {
      printf("  plumes        FAILED: no design sprite could be measured\n");
      plume_bad++;
    }
  }

  // ── the mounts' own art, all the way to the pixels ──
  //
  // A turning turret is a chain of four links and every one of them fails in
  // silence. The cut takes the patch out of the drawing — a mount with no patch
  // keeps its barrels painted on the hull and never moves, which looks exactly
  // like a mount with no traverse. The design carries the pivot and the reach —
  // zero, and the barrels turn about the corner of the picture and the flash
  // leaves the middle of the ship. The fixture record carries the handle — zero,
  // and the client draws nothing at all. And the bridge serves that handle's
  // pixels: a handle outside the sprite table is refused without a word, which is
  // what the first version of this did.
  //
  // So this walks the chain the way the client walks it — `player_fixtures`, then
  // `sprite_meta`, then `sprite_pixels` — and prints the numbers a screenshot
  // cannot be counted for.
  int mount_bad = 0;
  int pin_bad = 0;
  {
    int32_t fix[HF_UI_FIX_STRIDE * 32];
    const int n = hf_bridge_player_fixtures(&br, fix, (int)(sizeof fix / sizeof fix[0]));
    int guns = 0, with_art = 0, reached = 0;
    float reach_best = 0.0f;
    int patch_w = 0, patch_h = 0;
    int32_t meta[4];
    static uint8_t px[512 * 512 * 4];
    for (int i = 0; i < n; i++) {
      const int32_t *rec = &fix[i * HF_UI_FIX_STRIDE];
      if (rec[0] != 2) continue;
      guns++;
      if (rec[7] <= 0) continue;
      with_art++;
      if (getenv("HF_MOUNT_TRACE")) {
        printf("  mounts        gun %d: handle %d pivot %.0f,%.0f reach %.1f art %.2f rad run %.2f\n", guns,
               (int)rec[7], (double)rec[8], (double)rec[9], (double)rec[6] * 0.001, (double)rec[10] * 0.001,
               (double)rec[2] * 0.001);
      }
      if (!hf_bridge_sprite_meta(&br, rec[7], meta)) continue;
      if (meta[0] <= 0 || meta[1] <= 0) continue;
      if ((size_t)meta[0] * (size_t)meta[1] * 4 > sizeof px) continue;
      if (!hf_bridge_sprite_pixels(&br, rec[7], px)) continue;
      int opaque = 0;
      for (int k = 0; k < meta[0] * meta[1]; k++) {
        if (px[k * 4 + 3] > 0) opaque++;
      }
      if (opaque == 0) continue;
      if (rec[8] < 0 || rec[8] >= meta[0] || rec[9] < 0 || rec[9] >= meta[1]) continue;
      if (rec[6] <= 0) continue;
      reached++;
      if (patch_w == 0) {
        patch_w = meta[0];
        patch_h = meta[1];
      }
      const float r = (float)rec[6] * 0.001f;
      if (r > reach_best) reach_best = r;
    }
    printf("  mounts        %d guns, %d with their own art, %d of those readable to the last pixel; "
           "largest patch %dx%d, longest reach %.1f units\n",
           guns, with_art, reached, patch_w, patch_h, (double)reach_best);
    if (guns < 3 || with_art != guns || reached != guns) {
      printf("  mounts        FAILED: the client would draw %d of %d mounts\n", reached, guns);
      mount_bad++;
    }
  }

  // ── the fit, and the picker that fills it ──
  //
  // A new weapon goes into the mount the player picks, and a headless run picks
  // for itself — so this is where the picker path gets exercised in a bench run
  // at all. Two things are worth failing over and neither is visible anywhere
  // else: a fit with a hole in it (a mount below `n_weapons` with nothing in it,
  // which is what a placement that skipped a mount would leave behind), and a
  // run that was handed weapons and never offered a mount for one of them.
  int fit_bad = 0;
  {
    int32_t fit[HF_UI_FIT_CAP];
    const int got = hf_bridge_fit_state(&br, fit, HF_UI_FIT_CAP);
    const int n_fit = got > 0 ? (int)fit[3] : 0;
    const int n_mounts = got > 0 ? (int)fit[4] : 0;
    int holes = 0;
    char line[256];
    int at = 0;
    for (int i = 0; i < n_fit && i < n_mounts; i++) {
      const int32_t *r = &fit[HF_UI_FIT_HEADER + i * HF_UI_FIT_STRIDE];
      if (r[0] < 0) {
        holes++;
        continue;
      }
      const char *name = "";
      char nm[64];
      if (hf_bridge_weapon_name(r[0], nm, (int)sizeof nm) >= 0) name = nm;
      const int room = (int)sizeof line - at - 1;
      if (room > 8) {
        const int wrote = snprintf(line + at, (size_t)room, "%s%s %d", at ? ", " : "", name, (int)r[2]);
        if (wrote > 0) at += wrote;
      }
    }
    line[at < (int)sizeof line ? at : (int)sizeof line - 1] = '\0';
    printf("  fit           %d of %d mounts: %s\n", n_fit, n_mounts, at ? line : "(empty)");
    printf("  picker        %u weapons offered a mount, %u installed over an existing weapon\n",
           (unsigned)br.battle.mounts_offered, (unsigned)br.battle.mounts_replaced);
    if (holes) {
      printf("  fit           FAILED: %d mount(s) below the end of the fit are empty\n", holes);
      fit_bad++;
    }
    if (br.battle.mounts_offered > 0 && br.battle.mounts_offered < (uint32_t)br.battle.mounts_replaced) {
      printf("  fit           FAILED: more replacements than offers\n");
      fit_bad++;
    }
  }

  const int stats = HF_SNAP_HEADER + HF_SNAP_CAMERA;
  printf("  run           time %.1fs  outcome %d  level %d  kills %.0f\n", br.battle.run_time,
         (int)f32[HF_SH_OUTCOME], (int)f32[HF_SH_LEVEL], f32[stats + HF_SS_KILLS]);
  printf("  player        hull %.2f  shield %.2f  state %d  lvl %.0f  boss %.0f\n", f32[stats + HF_SS_HULL_FRAC],
         f32[stats + HF_SS_SHIELD_FRAC], (int)f32[stats + HF_SS_SHIELD_STATE], f32[stats + HF_SS_LEVEL],
         f32[stats + HF_SS_BOSSES]);
  printf("  sprites       %d live, largest %dx%d\n", sprites_seen, max_sprite_w, max_sprite_h);
  printf("  flashes       %d ticks with one, at most %d at once, %d bad records\n", flash_ticks, flash_max,
         flash_bad);
  printf("  layout        %d ticks where the sections did not add up\n", layout_bad);
  printf("  engines       drive under way on %.0f%% of ticks (peak %.2f), thrusters on %.0f%% (peak %.2f)\n",
         drive_n ? 100.0 * (double)drive_lit / (double)drive_n : 0.0, (double)drive_peak,
         drive_n ? 100.0 * (double)steer_lit / (double)drive_n : 0.0, (double)steer_peak);
  printf("  test hull     %d enemies of %s, %d of destroyer size or bigger that were not\n", pin_seen,
         "FR-01_MULTI_ROLE", pin_other);
  if (pin_seen == 0 || pin_other > 0) {
    printf("  test hull     FAILED: the pin %s\n", pin_seen == 0 ? "matched nothing" : "let another hull through");
    pin_bad++;
  }
  printf("  spacing       closest pair %.2f of touching, at tick %d; %d ticks with an overlap (worst %d pairs)\n",
         (double)closest_pair, closest_tick, overlap_ticks, overlap_worst);

  // ── is the relief the shader invents actually the ship's shape? ──
  //
  // The renderer derives a normal from the sprite by treating brightness as
  // height: the slope between a texel and its neighbour becomes the surface.
  // That is a guess about paint as much as about shape. A hull is drawn with
  // flat panels of different colours, and a boundary between two coplanar panels
  // is a large brightness step — so the shader draws a lit ridge down a seam
  // that is not there. The question "does this hull need a baked normal map" is
  // exactly the question "how much of the relief it draws comes from the paint
  // rather than from the construction".
  //
  // Measured directly: the mean brightness gradient per pixel inside modules,
  // away from their edges, against the same at the module edges. If the two are
  // close, the relief is mostly the paint.
  {
    int32_t meta[4];
    const int d = br.battle.art_start;
    if (d >= 0 && hf_bridge_design_sprite(&br, d, meta, NULL)) {
      const int w = meta[0], h = meta[1];
      uint8_t *px = malloc((size_t)w * (size_t)h * 4);
      const hf_ship_design *des = &br.battle.designs[d];
      if (px && hf_bridge_design_sprite(&br, d, meta, px)) {
        int *owner = malloc((size_t)w * (size_t)h * sizeof(int));
        for (int i = 0; i < w * h; i++) owner[i] = -1;
        for (int m = 0; m < des->n_mods; m++) {
          const hf_module *mo = &des->mods[m];
          for (int y = mo->py; y < mo->py + mo->ph; y++) {
            if (y < 0 || y >= h) continue;
            for (int x = mo->px; x < mo->px + mo->pw; x++) {
              if (x < 0 || x >= w) continue;
              owner[y * w + x] = m;
            }
          }
        }
        double inside = 0.0, edge = 0.0;
        long n_in = 0, n_edge = 0;
        for (int y = 1; y + 1 < h; y++) {
          for (int x = 1; x + 1 < w; x++) {
            const int o = owner[y * w + x];
            if (o < 0 || px[((size_t)y * w + x) * 4 + 3] == 0) continue;
            // The brightness gradient, which is the quantity the shader
            // differentiates to get its normal.
            const float l = 0.299f * px[((size_t)y * w + x - 1) * 4 + 0] +
                            0.587f * px[((size_t)y * w + x - 1) * 4 + 1] +
                            0.114f * px[((size_t)y * w + x - 1) * 4 + 2];
            const float rgt = 0.299f * px[((size_t)y * w + x + 1) * 4 + 0] +
                              0.587f * px[((size_t)y * w + x + 1) * 4 + 1] +
                              0.114f * px[((size_t)y * w + x + 1) * 4 + 2];
            const float up = 0.299f * px[((size_t)(y - 1) * w + x) * 4 + 0] +
                             0.587f * px[((size_t)(y - 1) * w + x) * 4 + 1] +
                             0.114f * px[((size_t)(y - 1) * w + x) * 4 + 2];
            const float dn = 0.299f * px[((size_t)(y + 1) * w + x) * 4 + 0] +
                             0.587f * px[((size_t)(y + 1) * w + x) * 4 + 1] +
                             0.114f * px[((size_t)(y + 1) * w + x) * 4 + 2];
            const float grad = fabsf(rgt - l) + fabsf(dn - up);
            const hf_module *mo = &des->mods[o];
            const int dx = x - mo->px < mo->px + mo->pw - 1 - x ? x - mo->px : mo->px + mo->pw - 1 - x;
            const int dy = y - mo->py < mo->py + mo->ph - 1 - y ? y - mo->py : mo->py + mo->ph - 1 - y;
            if (dx < 2 || dy < 2) {
              edge += grad;
              n_edge++;
            } else {
              inside += grad;
              n_in++;
            }
          }
        }
        const double mi = n_in ? inside / (double)n_in : 0.0;
        const double me = n_edge ? edge / (double)n_edge : 0.0;
        printf("  relief        albedo:  gradient %5.0f inside modules, %5.0f at their edges"
               "  -> %3.0f%% of the relief drawn from it is paint\n",
               mi, me, me > 0.0 ? 100.0 * mi / me : 0.0);

        // And the same measurement on what was baked instead. The claim is not
        // that the normal map is prettier, it is that it inverts this ratio: a
        // surface built from the construction has flat plates and steep joins,
        // so nearly all of its gradient is at the joins.
        //
        // Measured on the same pixels, by the same rule, so the two lines are
        // the same question asked of two answers.
        uint8_t *nrm = malloc((size_t)w * (size_t)h * 4);
        if (nrm) {
          const int handle = i32[HF_SSI_SPRITE]; // only meaningful for ship[0]
          (void)handle;
          // The design's own handle: the sprite table is keyed by handle, and a
          // design's pristine artwork is claimed every frame it is on screen.
          int32_t nm[4];
          const bool got = hf_bridge_design_normal(&br, d, nm, nrm) && nm[0] == w && nm[1] == h;
          if (got) {
            double ni = 0.0, ne = 0.0;
            long nni = 0, nne = 0;
            for (int y = 1; y + 1 < h; y++) {
              for (int x = 1; x + 1 < w; x++) {
                const int o = owner[y * w + x];
                if (o < 0) continue;
                // The tilt the map encodes, which is the quantity the shader
                // actually uses.
                const float xm = (float)nrm[((size_t)y * w + x - 1) * 4 + 0] / 255.0f * 2.0f - 1.0f;
                const float xp = (float)nrm[((size_t)y * w + x + 1) * 4 + 0] / 255.0f * 2.0f - 1.0f;
                const float ym = (float)nrm[((size_t)(y - 1) * w + x) * 4 + 1] / 255.0f * 2.0f - 1.0f;
                const float yp = (float)nrm[((size_t)(y + 1) * w + x) * 4 + 1] / 255.0f * 2.0f - 1.0f;
                const float grad = fabsf(xp - xm) + fabsf(yp - ym);
                const hf_module *mo = &des->mods[o];
                const int dx = x - mo->px < mo->px + mo->pw - 1 - x ? x - mo->px : mo->px + mo->pw - 1 - x;
                const int dy = y - mo->py < mo->py + mo->ph - 1 - y ? y - mo->py : mo->py + mo->ph - 1 - y;
                if (dx < 2 || dy < 2) {
                  ne += grad;
                  nne++;
                } else {
                  ni += grad;
                  nni++;
                }
              }
            }
            const double bmi = nni ? ni / (double)nni : 0.0;
            const double bme = nne ? ne / (double)nne : 0.0;
            printf("  relief        baked:   gradient %5.2f inside modules, %5.2f at their edges"
                   "  -> %3.0f%% of the relief drawn from it is paint\n",
                   bmi, bme, bme > 0.0 ? 100.0 * bmi / bme : 0.0);
          } else {
            printf("  relief        baked:   no normal map reached the bridge\n");
          }
          free(nrm);
        }
        free(owner);
      }
      free(px);
    }
  }

  // ── and what losing the manoeuvring thrusters costs ──
  //
  // The only way to check this is to take a hull, shoot its RCS modules off one
  // at a time and watch the number the turning code reads. A generated hull has
  // no RCS modules at all, so it must come back as 1 both times — a fact worth
  // asserting, because the default is the difference between the whole
  // procedural roster turning and none of it doing so.
  {
    static const struct {
      const char *what;
      int design;
    } CASES[] = {{"drawn", -1}, {"made", 1}};
    for (int c = 0; c < 2; c++) {
      static hf_bridge t;
      if (!hf_bridge_start(&t, seed, "duel", 800, 600)) break;
      const int design = CASES[c].design < 0 ? t.battle.art_start : CASES[c].design;
      hf_enemy *e = design >= 0 ? hf_battle_spawn_enemy(&t.battle, t.gfx.ren, design, 400.0f) : NULL;
      if (e) {
        const float before = hf_ship_manoeuvre(&e->ship);
        int rcs = 0;
        for (int i = 0; i < e->ship.design->n_mods; i++) {
          if (e->ship.design->mods[i].kind == HF_CELL_RCS && e->ship.alive[i]) {
            e->ship.alive[i] = 0;
            rcs++;
          }
        }
        const float after = hf_ship_manoeuvre(&e->ship);
        printf("  manoeuvre     %-6s %d rcs module(s), authority %.2f with them, %.2f without\n",
               CASES[c].what, rcs, (double)before, (double)after);
      }
      hf_bridge_stop(&t);
    }
  }

  // ── and what a hull does when it comes apart ──
  //
  // Two hulls, because they fail differently: a capital sheds a dozen sections
  // and has room for them all to miss each other, and a fighter comes apart into
  // two or three pieces that start out touching.
  {
    static const struct {
      const char *what;
      int design;
    } CASES[] = {
        {"capital", HF_BOSS_DESIGN_BASE},
        {"fighter", 0},
        // A drawn hull, which is the case that could not come apart at all: its
        // modules all had kind EMPTY, so it had no spine for the fuse to watch.
        {"drawn", 26},
    };
    for (int c = 0; c < 3; c++) {
      breakup_report rep;
      if (!breakup_drill(seed, CASES[c].design, &rep)) {
        printf("  breakup %-8s FAILED to come apart at all\n", CASES[c].what);
        continue;
      }
      printf("  breakup %-8s shed %3d bodies  separation %.2f at death, %.2f worst over 2s  overlap on %3d/120  "
             "speed %5.1f  spin %4.2f  spread %4.0f in 2s  %d with no motion\n",
             CASES[c].what, rep.shed, (double)rep.sep_now, (double)rep.sep_later, rep.overlap_ticks,
             (double)rep.mean_speed, (double)rep.spin, (double)rep.spread_2s, rep.bad_velocity);
    }
  }

  // Sample the first ship record so the reader's offsets can be eyeballed
  // against the writer's.
  const int ships_at = HF_SNAP_HEADER + HF_SNAP_CAMERA + HF_SNAP_STATS;
  if (ships > 0) {
    printf("  ship[0]       sprite %d flags 0x%02x tier %d design %d size %d mat %d mods %d\n", i32[HF_SSI_SPRITE],
           i32[HF_SSI_FLAGS], i32[HF_SSI_TIER], i32[HF_SSI_DESIGN], i32[HF_SSI_SIZE], i32[HF_SSI_MATERIAL],
           i32[HF_SSI_MODS_ALIVE]);
    printf("  ship[0]       pos %.0f,%.0f rot %.1f scale %.4f hull %.2f\n", f32[ships_at + HF_SSH_X],
           f32[ships_at + HF_SSH_Y], f32[ships_at + HF_SSH_ROT], f32[ships_at + HF_SSH_WORLD_PER_PX],
           f32[ships_at + HF_SSH_HULL_FRAC]);
  }

  // Prove the pixel path: read a live sprite back and write it as a PNG, so the
  // artwork can be inspected rather than assumed.
  int handle = 0;
  for (int h = 1; h < HF_SPRITE_MAX; h++) {
    int32_t meta[4];
    if (!hf_bridge_sprite_meta(&br, h, meta) || meta[0] <= 0) continue;
    if (meta[0] == max_sprite_w) {
      handle = h;
      break;
    }
  }
  if (handle) {
    int w = 0, h = 0;
    uint8_t *px = read_whole_sprite(&br, handle, &w, &h);
    if (!px) {
      printf("  sprite read   FAILED: %s\n", hf_bridge_last_error());
    } else {
      // Count the opaque pixels: a sprite that read back as all-zero would
      // still be a valid PNG, and would look like a rendering bug in Godot
      // rather than a readback bug here.
      long opaque = 0;
      for (long i = 0; i < (long)w * h; i++) {
        if (px[i * 4 + 3] > 0) opaque++;
      }
      SDL_Surface *surf = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, px, w * 4);
      if (surf) {
        // The RGBA writer, not the plain one. `hf_png_save` normalises to XRGB
        // on its way out, which drops the alpha channel — and a sprite's
        // transparent background is black, so the file it wrote was of a black
        // rectangle with a black ship on it. Every dumped sprite this check has
        // ever produced looked like that, and none of them was ever opened.
        //
        // Into `build/` and not into the working directory, because this is a
        // debug dump and the working directory is the repository: the harness is
        // run from `godot/ext` by `make check`, so the file landed on top of the
        // *tracked* `godot/ext/bridge-sprite.png` on every verification run and
        // left the tree dirty. `docs/review.md` names this file as the example of
        // an artefact that should never have been tracked.
        static const char *const dump = "build/bridge-sprite.png";
        hf_png_save_rgba(dump, surf);
        SDL_DestroySurface(surf);
      }
      printf("  sprite read   handle %d  %dx%d  %ld opaque px (%.1f%%)\n", handle, w, h, opaque,
             100.0 * (double)opaque / ((double)w * h));
      printf("                wrote build/bridge-sprite.png\n");
      free(px);
    }
  }

  // ── every design, on its own ──
  //
  // Dumping the largest live sprite answers a question about the hull that
  // happens to be biggest, and the biggest one is the player's: baked into a
  // render target. A drawn enemy hull never goes near that path — its pixels
  // come off the surface it was loaded from — so a clean dump of the player's
  // artwork says nothing at all about the enemies, and reading one as evidence
  // about the other is a mistake this project has already made once.
  //
  // With HF_CHECK_DESIGNS set, one PNG per design into `.hull-dump/`, which is
  // the only way to answer "are the pixels Godot will receive the pixels the
  // artist drew". Off by default because it is forty-odd files, and a check that
  // litters the tree is a check that gets run with its output ignored.
  //
  // The count that runs always is the one that would have caught the bug this
  // was written for: a design whose artwork is not there at all. An enemy with
  // no sprite of its own is invisible rather than wrong, and an invisible enemy
  // looks exactly like an enemy that has not spawned.
  {
    int32_t meta[4];
    const int n_designs = br.battle.n_designs;
    const bool dump = SDL_getenv("HF_CHECK_DESIGNS") != NULL;
    int with_art = 0, drawn = 0, missing = 0;
    if (dump) mkdir(".hull-dump", 0755);
    for (int d = 0; d <= n_designs; d++) {
      if (!hf_bridge_design_sprite(&br, d, meta, NULL)) {
        missing++;
        continue;
      }
      with_art++;
      const int w = meta[0], h = meta[1];
      if (w <= 0 || h <= 0) continue;
      // A drawn hull is a pirate: the only faction whose artwork comes from a
      // file rather than from the generator.
      const bool is_drawn = meta[2] == (int32_t)HF_FACTION_PIRATE;
      if (is_drawn) drawn++;
      if (!dump) continue;
      uint8_t *px = malloc((size_t)w * (size_t)h * 4);
      if (!px) continue;
      if (!hf_bridge_design_sprite(&br, d, meta, px)) {
        free(px);
        continue;
      }
      long opaque = 0;
      for (long i = 0; i < (long)w * h; i++) {
        if (px[i * 4 + 3] > 0) opaque++;
      }
      char path[256];
      snprintf(path, sizeof path, ".hull-dump/design-%02d.png", d);
      SDL_Surface *surf = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, px, w * 4);
      if (surf) {
        hf_png_save_rgba(path, surf);
        SDL_DestroySurface(surf);
      }
      // The player's design is the one past the end of the roster, and it is
      // the only one whose artwork is baked rather than drawn; saying which is
      // which here is what keeps a later reader from comparing the wrong pair.
      printf("  design %2d     %3dx%-3d f%d s%d  %5.1f%% opaque%s\n", d, w, h, meta[2], meta[3],
             100.0 * (double)opaque / ((double)w * h), d == n_designs ? "  (player, baked)" : "");
      free(px);
    }
    printf("  designs       %d in the roster, %d with artwork (%d drawn), %d without\n", n_designs + 1, with_art,
           drawn, missing);

    // What a drawn hull is made of, one line per kind.
    //
    // This is the check that matters for the drawn ships, and it is not a
    // cosmetic one. Every module of a drawn hull used to have kind EMPTY, and
    // kind is what the whole damage model reads: armour takes the hit first, a
    // failing spar lights the break fuse, a weapon module is what a hardpoint
    // is. A hull of featureless cells has no plating, no spine to break and no
    // guns to shoot off — and its structure can never fail, because the fuse
    // needs two spars. A pirate ship could not come apart at all.
    if (n_designs >= 0) {
      // `art_start` is the roster's own marker for the first design that came
      // from a drawing. Filtering on faction and size instead found a *generated*
      // pirate destroyer — the generated roster still holds one of each — and
      // printed the anatomy of the wrong kind of hull.
      const int first_drawn = br.battle.art_start;
      if (first_drawn >= 0 && first_drawn < n_designs) {
        const hf_ship_design *d = &br.battle.designs[first_drawn];
        int kinds[HF_CELL_KIND_COUNT];
        memset(kinds, 0, sizeof kinds);
        for (int i = 0; i < d->n_mods; i++) kinds[d->mods[i].kind]++;
        printf("  anatomy       drawn  design %2d (%3dx%-3d px, %3.0f units), %3d modules:", first_drawn,
               d->sprite_w, d->sprite_h, (double)d->length, d->n_mods);
        for (int k = 1; k < HF_CELL_KIND_COUNT; k++) {
          if (kinds[k]) printf(" %s %d", hf_cell_kind_name((hf_cell_kind)k), kinds[k]);
        }
        printf("\n");

        // And a generated hull of the same class beside it, because the two are
        // supposed to be the same kind of object. A drawn capital whose keel is
        // half its modules cannot be broken in half until it is nearly dead,
        // while a generated one breaks at a third — and that difference is
        // invisible until the two are printed on consecutive lines.
        for (int g = 0; g < first_drawn; g++) {
          const hf_ship_design *gd = &br.battle.designs[g];
          if (!gd->sprite || gd->size != d->size) continue;
          int gk[HF_CELL_KIND_COUNT];
          memset(gk, 0, sizeof gk);
          for (int i = 0; i < gd->n_mods; i++) gk[gd->mods[i].kind]++;
          printf("  anatomy       made   design %2d (%3dx%-3d px, %3.0f units), %3d modules:", g, gd->sprite_w,
                 gd->sprite_h, (double)gd->length, gd->n_mods);
          for (int k = 1; k < HF_CELL_KIND_COUNT; k++) {
            if (gk[k]) printf(" %s %d", hf_cell_kind_name((hf_cell_kind)k), gk[k]);
          }
          printf("\n");
          break;
        }
      }
    }
    if (dump) printf("                wrote .hull-dump/design-*.png\n");
  }

  // ── sound ──
  //
  // Nobody here can hear anything, so the claims are the ones that can be
  // checked: every event has a sound behind it, and no sound is silent. That
  // second one matters — a mixer that "initialises without error" and produces
  // silence is the exact failure mode audio has and screenshots do not.
  static float pcm[HF_SND_MAX_FRAMES * 2];
  const int n_snd = hf_bridge_sound_count();
  int silent = 0, total_frames = 0, shortest = HF_SND_MAX_FRAMES, longest = 0;
  for (int id = 0; id < n_snd; id++) {
    const int frames = hf_bridge_sound_render(&br, id, pcm, HF_SND_MAX_FRAMES);
    if (frames <= 0) {
      silent++;
      continue;
    }
    float peak = 0.0f;
    for (int i = 0; i < frames * 2; i++) {
      const float v = pcm[i] < 0.0f ? -pcm[i] : pcm[i];
      if (v > peak) peak = v;
    }
    if (peak < 0.001f) silent++;
    total_frames += frames;
    if (frames < shortest) shortest = frames;
    if (frames > longest) longest = frames;
  }
  printf("  sound         %d events, %d silent, %d frames total (%.2fs shortest, %.2fs longest)\n", n_snd, silent,
         total_frames, (double)shortest / HF_SND_RATE, (double)longest / HF_SND_RATE);

  // Re-run a short stretch with capture on, to prove the event stream a host
  // would play is actually populated.
  static float ev[HF_SND_EVENT_CAP];
  hf_snd_capture(true);
  int captured = 0, loudest_at = -1;
  float loudest = 0.0f;
  for (int t = 0; t < 600; t++) {
    hf_bridge_step(&br, HF_TICK_DT);
    const int n = hf_bridge_sound_events(&br, ev, HF_SND_EVENT_CAP);
    for (int i = 0; i < n; i++) {
      captured++;
      if (ev[i * HF_SND_EVENT_STRIDE + 3] > loudest) {
        loudest = ev[i * HF_SND_EVENT_STRIDE + 3];
        loudest_at = (int)ev[i * HF_SND_EVENT_STRIDE];
      }
    }
  }
  printf("  sound events  %d captured over 10s, loudest gain %.2f (id %d)\n", captured, loudest, loudest_at);
  // The seven recorded files were in the bank and never in a voice. This is the
  // number that says whether they are heard; zero means the bank is a promise.
  printf("  recordings    %d files in the bank, %llu voices started on one\n", hf_snd_recording_count(),
         (unsigned long long)hf_snd_recordings_played());
  if (captured == 0) {
    printf("  FAIL: the mixer produced no events; a window would play nothing\n");
  }
  if (silent > 0) {
    printf("  FAIL: %d sounds render as silence\n", silent);
  }

  hf_bridge_stop(&br);
  // ── a person at the controls ─────────────────────────────────────────────
  //
  // The bug this exists for: with `bot` set to NULL — which is what the host
  // does the moment the player touches anything — the simulation zeroed the
  // input axes at the top of every tick and read them at the bottom, while the
  // host filled them in between. The ship flew itself and answered nothing, and
  // every other check in this file passed, because a bot flying the ship is
  // exactly what the other checks expect.
  //
  // So: no bot, full thrust on one axis, and the hull has to move that way.
  {
    // One bridge, started twice, and not two on the stack at once: `hf_bridge`
    // holds the sprite table and the damage masks for every hull in the game and
    // is measured in megabytes, so a second one in the same frame is a stack
    // overflow rather than a second run.
    static hf_bridge hb;
    float moved[2] = {0.0f, 0.0f};
    // Two half-seconds: one under the caller's hand, one coasting. The absolute
    // distance cannot be the test any more, and that is the tempo rather than a
    // fix — a capital now takes seconds to reach its ceiling on purpose
    // (docs/reference-starsector.md, "главный вывод"), so half a second of
    // thrust is a few units where the twenty this used to ask for was written
    // for a hull that reached its top speed in half a second. What the check is
    // about is whether the caller is heard at all: the bug it was written for
    // left the ship flying itself, and a ship flying itself does the *same*
    // thing under thrust and under no thrust.
    for (int pass = 0; pass < 2; pass++) {
      if (!hf_bridge_start(&hb, seed, "duel", 800, 600)) {
        printf("  input         could not start the %s run to test\n", pass ? "coasting" : "thrust");
        input_bad = 1;
        continue;
      }
      hb.battle.bot = NULL; // what reset_input() does
      const float x0 = hb.battle.player.x, y0 = hb.battle.player.y;
      for (int t = 0; t < 30; t++) {
        // Along the keel, which is the axis W and S command: on a hull with its
        // own mounts the helm is keyed rather than pointer-led, and the forward
        // axis is the one a hand on the controls moves first.
        hb.battle.in_x = 0.0f;
        hb.battle.in_y = pass == 0 ? 1.0f : 0.0f;
        hb.battle.aim_valid = false;
        hf_bridge_step(&hb, HF_TICK_DT);
      }
      const float dx = hb.battle.player.x - x0, dy = hb.battle.player.y - y0;
      moved[pass] = sqrtf(dx * dx + dy * dy);
      hf_bridge_stop(&hb);
    }
    const float moved_by_hand = moved[0], coasted = moved[1];
    printf("  input         half a second: %.1f units under thrust, %.1f coasting\n", (double)moved_by_hand,
           (double)coasted);
    // A hull under no thrust at all coasts straight: measured, a capital under
    // the caller's hand covers 2.7 units in half a second and one left alone
    // covers none of them. So the test is that the hand is *heard* — more than
    // coasting by a margin that is not noise, and more than a floor that a
    // zeroed input cannot reach, because a run with the input thrown away is
    // bit for bit the coasting run.
    if (moved_by_hand < 1.0f || moved_by_hand < coasted * 2.0f + 0.5f) {
      printf("  input         FAILED: the caller's input was not honoured\n");
      input_bad = 1;
    }
  }

  // ── how heavy she is, as numbers ─────────────────────────────────────────
  //
  // "Корабли должны быть медленными и инертными" is a statement about a curve,
  // and a curve can be measured: how long the drive takes to wind up, how far
  // the hull runs on after the throttle closes, and how long a quarter turn
  // takes. All three are printed, and the two that would be *instant* in an
  // arcade game — the acceleration and the turn — are also asserted, because
  // "the ship has mass" is the kind of property that quietly disappears in a
  // refactor and is only ever noticed as a feeling.
  //
  // The command is a command and not a velocity: the drive winds up towards the
  // throttle (`hf_ship.drive`) and the nozzles towards the turn rate, so the
  // check is that the hull cannot reach its top speed inside a tick and cannot
  // come round a quarter turn inside one either.
  int handling_bad = 0;
  {
    enum { N = 60 * 14 };
    static float v_curve[N];
    static hf_bridge hb;
    if (!hf_bridge_start(&hb, seed, "duel", 800, 600)) {
      printf("  handling      could not start a run to measure\n");
      handling_bad = 1;
    } else {
      hb.battle.bot = NULL;
      float top = 0.0f, jump = 0.0f;
      float prev = 0.0f;
      for (int t = 0; t < N; t++) {
        hb.battle.in_y = -1.0f; // full ahead
        hb.battle.in_x = 0.0f;
        hb.battle.in_turn = 0.0f;
        hb.battle.aim_valid = false;
        hf_bridge_step(&hb, HF_TICK_DT);
        const hf_ship *p = &hb.battle.player;
        const float v = sqrtf(p->vx * p->vx + p->vy * p->vy);
        v_curve[t] = v;
        if (v > top) top = v;
        // The largest speed change in one tick, which is the whole of "a command
        // is not a velocity": an arcade hull would show one enormous jump on the
        // frame the key goes down.
        if (v - prev > jump) jump = v - prev;
        prev = v;
      }
      float t_half = -1.0f, t_90 = -1.0f;
      for (int t = 0; t < N; t++) {
        if (t_half < 0.0f && v_curve[t] >= top * 0.5f) t_half = (float)t * HF_TICK_DT;
        if (t_90 < 0.0f && v_curve[t] >= top * 0.9f) t_90 = (float)t * HF_TICK_DT;
      }
      // Throttle closed: how long the hull runs on, and how far.
      float coast_time = -1.0f, coast_dist = 0.0f;
      const float x0 = hb.battle.player.x, y0 = hb.battle.player.y;
      for (int t = 0; t < N; t++) {
        hb.battle.in_y = 0.0f;
        hb.battle.in_x = 0.0f;
        hb.battle.aim_valid = false;
        hf_bridge_step(&hb, HF_TICK_DT);
        const hf_ship *p = &hb.battle.player;
        const float v = sqrtf(p->vx * p->vx + p->vy * p->vy);
        if (coast_time < 0.0f && v <= top * 0.5f) {
          coast_time = (float)t * HF_TICK_DT;
          const float dx = p->x - x0, dy = p->y - y0;
          coast_dist = sqrtf(dx * dx + dy * dy);
        }
      }
      // And a quarter turn on the thrusters, from rest.
      hb.battle.player.vx = hb.battle.player.vy = 0.0f;
      const float rot0 = hb.battle.player.rot;
      float turn90 = -1.0f;
      for (int t = 0; t < 60 * 8; t++) {
        hb.battle.in_y = 0.0f;
        hb.battle.in_x = 0.0f;
        hb.battle.in_turn = 1.0f;
        hb.battle.aim_valid = false;
        hf_bridge_step(&hb, HF_TICK_DT);
        float turned = hb.battle.player.rot - rot0;
        while (turned > 3.14159265f) turned -= 6.28318531f;
        while (turned < -3.14159265f) turned += 6.28318531f;
        if (turn90 < 0.0f && fabsf(turned) >= 1.5707963f) turn90 = (float)t * HF_TICK_DT;
      }
      hf_bridge_stop(&hb);
      printf("  handling      ahead to %.0f u/s: half at %.1fs, 90%% at %.1fs; biggest one-tick jump %.2f u/s\n",
             (double)top, (double)t_half, (double)t_90, (double)jump);
      printf("  handling      throttle closed: half the speed after %.1fs and %.0f units of run-on; "
             "quarter turn in %.1fs\n",
             (double)coast_time, (double)coast_dist, (double)turn90);
      // The engine's own limit, with a margin for the drag term: a capital
      // accelerates at HF_PLAYER_ACCEL * thrust_mul, and one tick of that is the
      // most the speed may change. Instant would be tens of units in one tick.
      const float per_tick = 520.0f * 0.12f * HF_TICK_DT; // the capital's own numbers
      if (jump > per_tick * 1.5f + 0.5f) {
        printf("  handling      FAILED: the hull gained %.2f u/s in one tick, more than its engines can\n",
               (double)jump);
        handling_bad = 1;
      }
      if (turn90 < 0.25f) {
        printf("  handling      FAILED: a quarter turn in %.2fs is a hull with no mass\n", (double)turn90);
        handling_bad = 1;
      }
      if (coast_time < 1.0f) {
        printf("  handling      FAILED: the hull stopped in %.2fs, which is brakes and not inertia\n",
               (double)coast_time);
        handling_bad = 1;
      }
    }
  }

  // ── a hull on its break fuse ──────────────────────────────────────────────
  //
  // The check that the field above is really there, and really says what it
  // means. It needs its own run: a hull only reaches its fuse when it has lost
  // half its spine while still holding a core, which is a late fight between
  // large ships — the twenty-second run the rest of this file works on never
  // sees one, and the field would sit at zero through every other check here
  // without anyone noticing.
  //
  // The configurations are a search rather than a list of favourites. Which run
  // first produces a hull on its fuse is a fact about the balance curve, not
  // about the bridge, so several are tried and the first hit is enough. If none
  // of them ever gets there, this fails and says so: a check that can no longer
  // reach the state it tests has stopped testing anything.
  {
    static const struct {
      uint64_t seed;
      const char *bot;
      float seconds;
    } tries[] = {
        // Longer than they need to be, and more of them than were needed when
        // this was written. A hull can be destroyed by something else part way
        // through its fuse — one stopped at 0.261 — and the search is for a
        // fuse that finished, so it wants runs with several episodes in them
        // rather than the shortest run that shows one.
        {15, "swarm", 420.0f},
        {16, "swarm", 420.0f},
        {19, "duel", 420.0f},
        {23, "swarm", 420.0f},
        {11, "duel", 420.0f},
        {3, "duel", 420.0f},
        {5, "duel", 420.0f},
        {7, "duel", 420.0f},
        {13, "swarm", 420.0f},
        {21, "duel", 420.0f},
        {31, "swarm", 420.0f},
        {42, "duel", 420.0f},
    };
    const int n_tries = (int)(sizeof tries / sizeof tries[0]);
    fuse_stats st, best;
    memset(&best, 0, sizeof best);
    best.min_fuse = 2.0f;
    int found = 0, tried = 0, completed = 0, best_k = 0;
    // Keeps looking until it finds a fuse that burned all the way down.
    //
    // The first version stopped at the first run that saw a fuse at all, and
    // that is not the same thing: a hull can be destroyed by something else
    // before its fuse finishes — measured, one stopped at 0.261 — and the run
    // then fails a check about burning down without anything being wrong. The
    // search wants the state it tests, not merely a glimpse of it, so it keeps
    // the run that got furthest and carries on.
    for (int k = 0; k < n_tries && !completed; k++) {
      tried++;
      fuse_stats cur;
      // The fit this run is flown with: not the bot's own random build. The
      // claim under test is that a hull which is breaking up reports its fuse
      // through the snapshot all the way down, and whether a bot's chance
      // assortment of cards reaches a capital is a different question that this
      // check was quietly answering instead — the answer came down to one seed
      // in twelve, and adding one card to the upgrade pool moved that seed.
      // HF_FUSE_FIT raises the starting guns for the run; see hf_battle_init.
      SDL_setenv_unsafe("HF_FUSE_FIT", "6", 1);
      if (!fuse_run(tries[k].seed, tries[k].bot, tries[k].seconds, &cur, f32, i32)) {
        fuse_bad += cur.bad + cur.mismatched;
        printf("  fuse          seed %llu %s: no hull reached its fuse in %.0fs\n", (unsigned long long)tries[k].seed,
               tries[k].bot, tries[k].seconds);
        continue;
      }
      if (!found || cur.min_fuse < best.min_fuse) {
        best = cur;
        best_k = k;
        found = 1;
      }
      if (cur.min_fuse <= 0.10f) completed = 1;
    }
    st = best;
    if (found) {
      fuse_bad += st.bad + st.mismatched;
      printf("  fuse          seed %llu %s: first at %.1fs, %s, %d episode(s), %d lit ticks\n",
             (unsigned long long)tries[best_k].seed, tries[best_k].bot, (double)st.first_tick / HF_TICK_HZ,
             st.first_size == HF_SIZE_DESTROYER  ? "destroyer"
             : st.first_size == HF_SIZE_CRUISER ? "cruiser"
             : st.first_size == HF_SIZE_CAPITAL ? "capital"
                                                : "other",
             st.episodes, st.lit_ticks);
      printf("  fuse          fraction %.3f down to %.3f over the run, %d bad records, %d ticks disagreeing with "
             "the simulation\n",
             st.max_fuse, st.min_fuse, st.bad, st.mismatched);

      // Caught at the light, and watched all the way down. A field that is 1.0
      // whenever a hull is breaking, or 0.02 whenever it is, passes the range
      // check and the set comparison and still draws the wrong thing: the first
      // is a warning that never escalates and the second is a warning that is
      // already over. One tick of the fuse is HF_TICK_DT, so the first tick seen
      // can be at most that far below 1.
      const float onset = 1.0f - 2.0f * HF_TICK_DT / HF_BREAK_FUSE;
      if (st.max_fuse < onset) {
        printf("  fuse          FAILED: the highest fuse ever seen was %.3f; a fuse that lights is 1.0\n",
               st.max_fuse);
        fuse_bad++;
      }
      if (st.min_fuse > 0.10f) {
        printf("  fuse          FAILED: the lowest fuse ever seen was %.3f; a fuse that burns down reaches 0\n",
               st.min_fuse);
        fuse_bad++;
      }
    }
    if (!found) {
      printf("  fuse          FAILED: no hull reached its fuse in %d runs of the real game; the field is untested\n",
             tried);
      fuse_bad++;
    }
  }
  // Back to the game as it ships: the determinism check below, and anything
  // added after it, measures the real starting fit rather than the one this
  // guard asked for.
  SDL_setenv_unsafe("HF_FUSE_FIT", "0", 1);

  // ── the same seed twice, without a renderer ───────────────────────────────
  //
  // The same seed has to produce the same run. That was checked by rendering a
  // PNG in each build and comparing the files, which asks a question about
  // arithmetic through the renderer, and so needs a renderer present to answer
  // it — a GPU, or a software rasteriser, and a person to keep a queue running.
  //
  // Hashing the snapshot asks it directly. The snapshot is everything the
  // renderer is allowed to see, and it is written by the same function both
  // builds share, so two runs that hash the same have nothing left to draw
  // differently. Per tick rather than once at the end, so a divergence is
  // reported at the tick it starts instead of as "these differ somewhere".
  {
    static uint64_t hash_a[8192], hash_b[8192];
    const int want = ticks < 8192 ? ticks : 8192;
    const int got_a = run_hashed(seed, bot, want, hash_a, f32, i32);
    const int got_b = run_hashed(seed, bot, want, hash_b, f32, i32);

    int first_bad = -1;
    if (got_a < 0 || got_b < 0) {
      printf("  determinism   could not start a second run to compare\n");
      determinism_bad = 1;
    } else if (got_a != got_b) {
      first_bad = got_a < got_b ? got_a : got_b;
    } else {
      for (int t = 0; t < got_a; t++) {
        if (hash_a[t] != hash_b[t]) {
          first_bad = t;
          break;
        }
      }
    }

    if (first_bad >= 0) {
      printf("  determinism   FAILED: seed %llu diverged at tick %d\n", (unsigned long long)seed, first_bad);
      determinism_bad = 1;
    } else if (!determinism_bad) {
      // The fingerprint is a fold over every tick, not the last one. The last
      // tick's hash was printed here first, and it is a bad fingerprint: a tick
      // with no muzzle flash does not change when the flash colour does, so a
      // real change to the snapshot looked like no change at all. The check
      // itself was never wrong — it compares run against run, tick for tick —
      // but a diagnostic that cannot move is worse than none.
      uint64_t whole = 1469598103934665603ull;
      for (int t = 0; t < got_a; t++) whole = fnv1a(&hash_a[t], sizeof hash_a[t], whole);
      printf("  determinism   %d ticks of seed %llu hashed the same twice; whole run %016llx\n", got_a,
             (unsigned long long)seed, (unsigned long long)whole);
    }
  }

  // ── the mask against the picture ──────────────────────────────────────────
  //
  // Failures are counted above, during the run, because a mask is only worth
  // checking against a hull that is being shot at.
  if (mask_handles == 0) {
    // Not a failure, and the reason is a property of the model rather than a
    // loosened check: a grid belongs to a hull wearing its *own damaged*
    // artwork, so a run in which nothing was wounded has no grids to check —
    // which is most short runs, and every run the field starts empty. A short
    // harness run is 5 to 20 seconds; the wound drill needs an enemy with
    // modules left to take them off, and the wave system replaces a hull that
    // dies. What the GPU path actually depends on is checked where it can be
    // made to happen: `gpu damage path` in verify.sh dumps wounded hulls on
    // purpose and compares every pixel against what C drew.
    printf("  mask          no hull was wounded in %.0fs, so no grid to check (see `gpu damage path`)\n",
           seconds);
  } else if (mask_bad) {
    // Information rather than a failure, and the change is deliberate: the
    // shader used to erase the pixels of a module the grid calls dead, and C
    // does not — it repaints the hull and leaves whatever the repaint left. So
    // "a dead cell still has paint" is the *expected* state on this model, not a
    // disagreement, and a check that failed on it would forbid the design that
    // was measured into place. What is still a failure is a hull with no grid at
    // all, because then the shader has nothing to draw a wound from.
    printf("  mask          %d hulls, %ld cells: %ld dead cells still carry C's paint (expected: the "
           "shader keeps C's pixels)\n",
           mask_handles, mask_cells, mask_bad);
  } else {
    printf("  mask          %d hulls, %ld cells: %ld alive (%ld under other plating), %ld dead (every one a "
           "hole in the sprite), %ld with no module\n",
           mask_handles, mask_cells, mask_alive, mask_hidden, mask_dead, mask_empty);
  }

  // ── what the dump wrote ───────────────────────────────────────────────────
  //
  // The dump itself happens inside the run, at the last tick, while the bridge
  // is still being stepped: item 0.5's acceptance test is "zero pixels against
  // the C renderer" and the renderer that could take the other frame of that
  // comparison is the one that freezes this machine. So the comparison is done
  // offline — tools/check-damage.py replays the shader's arithmetic on the CPU
  // against the sprite C baked — and this only reports what was written.
  if (getenv("HF_DUMP_DAMAGE") && *getenv("HF_DUMP_DAMAGE"))
    printf("  dump          %d wounded hull(s) written to %s\n", g_dumped, getenv("HF_DUMP_DAMAGE"));

  if (flash_bad || layout_bad || input_bad || determinism_bad || fuse_bad || fit_bad || plume_bad || mount_bad ||
      pin_bad || handling_bad) {
    return 1;
  }
  return 0;
}
