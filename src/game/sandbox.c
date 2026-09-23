// sandbox.c — see sandbox.h.
#include "sandbox.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The drill's cadence and bite. Tuned so a module dies every few shots and a
// section comes loose every few seconds: fast enough to stay interesting,
// slow enough that the eye can follow what broke.
#define HF_DRILL_INTERVAL 0.13f
// `HF_DRILL_DAMAGE` overrides the bite. The default is the pacing the mode was
// tuned at — a module every few shots — and a much lighter bit is how the
// wounded-but-alive state gets held still long enough to look at, which is the
// state the visible-damage model exists for.
#define HF_DRILL_DAMAGE 24.0f
#define HF_RESPAWN_DELAY 2.6f

// Sandbox hulls carry deliberately thin shields and armour. The point of this
// mode is to show the structure coming apart, and a full durabiliy stack would
// mean twenty seconds of chipping paint before anything interesting happens.
#define HF_SANDBOX_SHIELD 34.0f
#define HF_SANDBOX_ARMOR 40.0f

// Where each hull sits in the parade.
static const struct {
  float x, y, rot;
} SLOTS[HF_SANDBOX_SHIPS] = {
    {-330.0f, -150.0f, 8.0f},  {40.0f, -120.0f, -4.0f},  {420.0f, -60.0f, 14.0f},
    {-260.0f, 190.0f, -10.0f}, {170.0f, 230.0f, 6.0f},   {470.0f, 180.0f, -8.0f},
};

static void place_ship(hf_sandbox *s, int i) {
  hf_ship *sh = &s->ships[i];
  hf_ship_heal(sh);
  sh->x = SLOTS[i].x;
  sh->y = SLOTS[i].y;
  sh->rot = SLOTS[i].rot * 0.017453292f;
  sh->vx = sh->vy = sh->ang_vel = 0.0f;
  sh->shield_max = HF_SANDBOX_SHIELD;
  sh->armor_max = HF_SANDBOX_ARMOR;
  sh->shield = sh->shield_max;
  sh->armor = sh->armor_max;
}

// Wounds a hull to a chosen depth in one step, before the first frame.
//
// The drill takes a hull apart over a minute, which is the right pacing for a
// demo and useless for a comparison: "pristine" and "wounded" end up being two
// different moments of two different runs. `HF_SANDBOX_WOUND=0.65` puts every
// hull at 65% of its modules, through the real damage path, so the two frames
// differ in exactly one thing.
static void wound_ship(hf_sandbox *s, SDL_Renderer *ren, hf_ship *sh, float keep) {
  const hf_ship_design *d = sh->design;
  const int want = (int)((float)d->n_mods * keep + 0.5f);
  const float cr = cosf(sh->rot), sr = sinf(sh->rot);

  // Candidates only: nothing that is a core, a magazine (whose chain would
  // finish the ship and leave nothing to look at), or close enough to a core
  // for a blast to reach it. A demonstration hull has to survive being wounded.
  int cand[HF_MOD_MAX], n_cand = 0;
  for (int i = 0; i < d->n_mods; i++) {
    if (d->mods[i].flags & HF_MODF_CORE) continue;
    if (d->mods[i].kind == HF_CELL_MAGAZINE) continue;
    bool clear = true;
    for (int j = 0; j < d->n_mods && clear; j++) {
      if (!(d->mods[j].flags & HF_MODF_CORE)) continue;
      const float dx = (float)(d->mods[j].gx - d->mods[i].gx);
      const float dy = (float)(d->mods[j].gy - d->mods[i].gy);
      if (sqrtf(dx * dx + dy * dy) < 2.2f) clear = false;
    }
    if (clear) cand[n_cand++] = i;
  }

  for (int k = 0; k < n_cand && sh->n_alive > want; k++) {
    const int i = cand[k];
    if (!sh->alive[i]) continue;
    // The local coordinates rotated into the world, which is what the damage
    // path wants: it looks the module up from the impact point.
    const float wx = sh->x + d->mods[i].wx * cr - d->mods[i].wy * sr;
    const float wy = sh->y + d->mods[i].wx * sr + d->mods[i].wy * cr;
    hf_hit_result r = hf_ship_damage(sh, ren, wx, wy, 999.0f, 0.0f, 1.0f, &s->rng, HF_PEN_KINETIC);
    if (r.n_chunks > 0) hf_ship_remove_chunks(sh, ren, &r);
  }

  // And the ones still on: scarred to different depths, so the hull shows the
  // whole range the model can draw rather than one shade of hurt.
  for (int i = 0; i < d->n_mods; i++) {
    if (!sh->alive[i] || (d->mods[i].flags & HF_MODF_CORE)) continue;
    const int roll = i % 4;
    if (roll == 3) continue;
    const float frac = (roll == 0) ? 0.85f : (roll == 1 ? 0.5f : 0.2f);
    const float amount = (float)d->mods[i].hp_max * (1.0f - frac);
    if (amount < 0.5f) continue;
    const float wx = sh->x + d->mods[i].wx * cr - d->mods[i].wy * sr;
    const float wy = sh->y + d->mods[i].wx * sr + d->mods[i].wy * cr;
    hf_hit_result r = hf_ship_damage(sh, ren, wx, wy, amount, 1.0f, 0.0f, &s->rng, HF_PEN_HEAVY);
    if (r.n_chunks > 0) hf_ship_remove_chunks(sh, ren, &r);
  }
}

bool hf_sandbox_init(hf_sandbox *s, SDL_Renderer *ren, uint64_t seed, bool organic_only) {
  memset(s, 0, sizeof *s);
  s->seed = seed;
  hf_rng_seed(&s->rng, seed, 0x5a2d);
  hf_debris_pool_init(&s->debris);
  hf_fx_init(&s->fx);

  // One hull of every faction, at a size big enough that its structure is
  // legible, plus one capital as the finale.
  for (int i = 0; i < HF_SANDBOX_SHIPS; i++) {
    const hf_faction f = organic_only ? HF_FACTION_SWARM : (hf_faction)(i % HF_FACTION_COUNT);
    hf_size_class sz = HF_SIZE_DESTROYER;
    if (i == HF_FACTION_COUNT) sz = HF_SIZE_CRUISER;
    if (i == HF_SANDBOX_SHIPS - 1) sz = HF_SIZE_CAPITAL;
    if (!hf_ship_generate(&s->designs[i], ren, &s->rng, f, sz)) {
      fprintf(stderr, "hulkfall: sandbox could not generate hull %d\n", i);
      s->n_designs = i;
      return i > 0;
    }
    s->n_designs = i + 1;
  }

  for (int i = 0; i < s->n_designs; i++) {
    hf_ship_attach(&s->ships[i], &s->designs[i], 0.0f, 0.0f, 0.0f);
    place_ship(s, i);
  }

  {
    const char *wound = getenv("HF_SANDBOX_WOUND");
    const float keep = wound ? (float)atof(wound) : 0.0f;
    if (keep > 0.0f && keep < 1.0f) {
      for (int i = 0; i < s->n_designs; i++) wound_ship(s, ren, &s->ships[i], keep);
    }
  }

  s->target = 0;
  s->zoom = 2.05f;
  // `HF_SANDBOX_ZOOM` sets the camera distance. 1.35 is what the battle camera
  // uses, so a frame taken here at that zoom is the honest test of whether
  // something reads in the game rather than only in the demo mode.
  {
    const char *z = getenv("HF_SANDBOX_ZOOM");
    if (z) {
      const float v = (float)atof(z);
      if (v > 0.05f && v < 20.0f) s->zoom = v;
    }
  }
  if (s->n_designs > 0) {
    s->cam_x = s->ships[0].x;
    s->cam_y = s->ships[0].y;
  }
  return true;
}

void hf_sandbox_free(hf_sandbox *s, SDL_Renderer *ren) {
  for (int i = 0; i < s->n_designs; i++) {
    hf_ship_detach(&s->ships[i]);
    hf_ship_design_free(&s->designs[i]);
  }
  hf_debris_pool_free(&s->debris, ren);
  s->n_designs = 0;
}

// Aims at a point that sweeps across the hull at a row which holds still for a
// few seconds before moving on.
//
// The staging matters more than it looks. A cut that drifts along the hull
// while it sweeps never finishes a transverse line, so the hull just collects
// rounder holes. Holding the row lets the weapon saw all the way across, and
// the moment the cut meets itself the section ahead of it has nothing holding
// it on — which is the failure this whole milestone exists to show.
static void aim_point(const hf_sandbox *s, const hf_ship *sh, float *wx, float *wy) {
  const hf_ship_design *d = sh->design;
  const float t = s->time;

  // One station per few seconds, chosen by a hash of the seed and the station
  // number: deterministic, and it does not consume the simulation's stream.
  const float station_len = 3.4f;
  const int station = (int)(t / station_len);
  uint64_t h = s->seed ^ ((uint64_t)station * 0x9e3779b97f4a7c15ULL);
  h ^= h >> 33;
  h *= 0xff51afd7ed558ccdULL;
  h ^= h >> 33;
  const float row_f = 0.24f + 0.62f * (float)(h % 1000u) / 1000.0f;

  int row = (int)(row_f * (float)(d->gh - 1) + 0.5f);
  if (row < 1) row = 1;
  if (row > d->gh - 2) row = d->gh - 2;

  const float lateral = sinf(t * 3.6f) * (d->halfw[row] + 0.9f);
  const float lx = lateral * d->cell;
  const float ly = ((float)row - ((float)d->gh - 1.0f) * 0.5f) * d->cell;

  const float c = cosf(sh->rot), sn = sinf(sh->rot);
  *wx = sh->x + lx * c - ly * sn;
  *wy = sh->y + lx * sn + ly * c;
}

// Fires one shot from the drill at the current target.
static void fire(hf_sandbox *s, SDL_Renderer *ren, hf_ship *sh) {
  float wx, wy;
  aim_point(s, sh, &wx, &wy);

  // Direction of the shot: from outside the hull towards the aim point, so
  // sparks and debris are thrown the way a real hit would throw them.
  const float ang = s->time * 2.1f;
  const float dirx = cosf(ang), diry = sinf(ang);

  s->aim_x = wx;
  s->aim_y = wy;
  s->shot_age = 0.0f;

  static float drill_damage = -1.0f;
  if (drill_damage < 0.0f) {
    const char *env = getenv("HF_DRILL_DAMAGE");
    drill_damage = env ? (float)atof(env) : HF_DRILL_DAMAGE;
    if (drill_damage <= 0.0f) drill_damage = HF_DRILL_DAMAGE;
  }

  const float before = (float)sh->n_alive;
  // The drill is a cutter on a mount: a sustained bit, which is the round type
  // that defeats heavy plate rather than bouncing off it. The sandbox is where
  // the structure is supposed to come apart, so it gets the tool that can.
  hf_hit_result hit = hf_ship_damage(sh, ren, wx, wy, drill_damage, dirx, diry, &s->rng, HF_PEN_KINETIC);
  s->shots++;

  if (!hit.any_damage) return;

  const int killed = (int)(before - (float)sh->n_alive) - 0;
  if (killed > 0) s->mods_destroyed += (uint64_t)killed;

  // Through the shared decision, not a private copy of it. The sandbox used to
  // have its own idea of what a hit looks like, which is precisely why a
  // living hull drilled here threw sparks.
  {
    const bool flesh = sh->design && sh->design->material == HF_MAT_FLESH;
    hf_hit_effects(&s->fx, &s->rng, flesh, sh->shield > 0.0f, hit.mods_destroyed > 0, wx, wy, dirx, diry);
  }

  // Every detached group becomes a body, using the pixels it already has.
  for (int c = 0; c < hit.n_chunks; c++) {
    const hf_chunk *ch = &hit.chunks[c];
    const float cx = sh->x + ch->local_x * cosf(sh->rot) - ch->local_y * sinf(sh->rot);
    const float cy = sh->y + ch->local_x * sinf(sh->rot) + ch->local_y * cosf(sh->rot);
    // Through the section spawner so the sandbox shows the same wreckage the
    // game does: a section big enough to be half a ship comes apart first.
    if (hf_debris_spawn_section(&s->debris, ren, &s->fx, sh, ch, dirx, diry, &s->rng) > 0) {
      s->chunks_detached++;
      const float size = (float)ch->n_mods;
      hf_fx_sparks(&s->fx, &s->rng, cx, cy, (cx - sh->x), (cy - sh->y), 12, 130.0f, hf_rgba(255, 200, 140, 240));
      hf_fx_smoke(&s->fx, &s->rng, cx, cy, 4 + ch->n_mods / 2, 20.0f, size * 0.5f + 3.0f);
    }
  }
  if (hit.n_chunks > 0) hf_ship_remove_chunks(sh, ren, &hit);

  // Anything that went off inside the hull, where it went off. Without this the
  // chain reaction is a number in the HUD and nothing on screen.
  for (int d = 0; d < hit.n_detonations; d++) {
    const hf_detonation *det = &hit.detonations[d];
    hf_fx_blast(&s->fx, &s->rng, det->x, det->y, det->r, 3);
    s->shake = fmaxf(s->shake, 0.5f);
  }
  if (hit.stopped == HF_STOP_RICOCHET) {
    // A deflection has to be unmistakable, or the sandbox teaches the wrong
    // lesson about what heavy plate does.
    hf_fx_sparks(&s->fx, &s->rng, wx, wy, hit.refl_x, hit.refl_y, 18, 320.0f, hf_rgba(198, 230, 255, 245));
    s->ricochets++;
  } else if (hit.stopped == HF_STOP_PLATE) {
    hf_fx_sparks(&s->fx, &s->rng, wx, wy, dirx, diry, 12, 170.0f, hf_rgba(255, 226, 190, 235));
    s->non_penned++;
  }
  if (hit.n_detonations > 0) s->detonations += hit.n_detonations;

  if (hit.fuse_lit) {
    // The structure went: the hull is on a fuse and this is the warning.
    hf_fx_mini_blast(&s->fx, &s->rng, sh->x, sh->y, sh->design->length * 0.35f,
                     sh->design && sh->design->material == HF_MAT_FLESH);
    s->shake = fmaxf(s->shake, 0.8f);
  }

  if (hit.core_lost) {
    // The reactor went: the rest of the hull comes apart at once.
    hf_fx_blast(&s->fx, &s->rng, sh->x, sh->y, 34.0f, 3);
    s->shake = 1.0f;
    s->flash = 0.85f;
    s->ships_lost++;
    s->respawn[s->target] = HF_RESPAWN_DELAY;
  }
}

void hf_sandbox_tick(hf_sandbox *s, SDL_Renderer *ren, float dt) {
  s->tick++;
  s->time += dt;

  // Slow drift, so the parade is alive and the parallax background moves.
  for (int i = 0; i < s->n_designs; i++) {
    hf_ship *sh = &s->ships[i];
    sh->rot += 0.055f * dt * (i % 2 ? -1.0f : 1.0f);

    if (s->respawn[i] > 0.0f) {
      s->respawn[i] -= dt;
      if (s->respawn[i] <= 0.0f) {
        s->respawn[i] = 0.0f;
        place_ship(s, i);
      }
    }
  }

  // Advance to the next hull once the current one has lost its reactor.
  if (s->respawn[s->target] <= 0.0f) {
    const hf_ship *t = &s->ships[s->target];
    if (!t->destroyed) {
      const int period = (int)(HF_DRILL_INTERVAL * (float)HF_TICK_HZ + 0.5f);
      if (period > 0 && (int)(s->tick % (uint64_t)period) == 0) fire(s, ren, &s->ships[s->target]);
    } else {
      // Move on to the next hull that is still standing.
      for (int k = 1; k <= s->n_designs; k++) {
        const int n = (s->target + k) % s->n_designs;
        if (!s->ships[n].destroyed) {
          s->target = n;
          break;
        }
      }
    }
  }

  hf_debris_tick(&s->debris, &s->fx, dt, &s->rng);
  hf_fx_tick(&s->fx, dt);

  // Follow the current victim. The lag is deliberate: a hard cut to the next
  // hull would make it hard to tell what just changed.
  {
    const hf_ship *t = &s->ships[s->target];
    const float k = 1.0f - powf(0.06f, dt); // frame-rate independent smoothing
    s->cam_x += (t->x - s->cam_x) * k;
    s->cam_y += (t->y - s->cam_y) * k;
  }
  if (s->shot_age < 1.0f) s->shot_age += dt;

  if (s->shake > 0.0f) s->shake = fmaxf(0.0f, s->shake - dt * 2.2f);
  if (s->flash > 0.0f) s->flash = fmaxf(0.0f, s->flash - dt * 2.6f);

  // The white flash on a kill decays in the renderer, but the shield/armour
  // regeneration is simulation, so it lives here.
  for (int i = 0; i < s->n_designs; i++) {
    hf_ship *sh = &s->ships[i];
    if (sh->destroyed) continue;
    if (sh->shield < sh->shield_max) sh->shield = fminf(sh->shield_max, sh->shield + 4.0f * dt);
    if (sh->flash > 0.0f) sh->flash = fmaxf(0.0f, sh->flash - dt * 4.5f);

    // Burning, and the last second of a hull whose structure has gone.
    hf_hit_result br = hf_ship_tick(sh, ren, &s->fx, &s->rng, dt);
    if (br.n_chunks > 0) {
      for (int c = 0; c < br.n_chunks; c++) {
        if (hf_debris_spawn_section(&s->debris, ren, &s->fx, sh, &br.chunks[c], 0.0f, 0.0f, &s->rng) > 0) {
          s->chunks_detached++;
        }
      }
      hf_ship_remove_chunks(sh, ren, &br);
    }
    if (br.core_lost) {
      hf_fx_blast(&s->fx, &s->rng, sh->x, sh->y, 40.0f, 3);
      s->shake = 1.0f;
      s->flash = 0.85f;
      s->ships_lost++;
      s->respawn[i] = HF_RESPAWN_DELAY;
    }
  }
}
