// world.c — see world.h.
//
// Milestone 0 content: enough motion to prove the fixed timestep, the seed,
// and the RNG stream are all wired up and reproducible. The demo ship flies a
// Lissajous path and its status bars drift, so two runs of the same seed must
// produce identical pixels — which is exactly what the self-test asserts.
#include "world.h"

#include <math.h>
#include <string.h>

#define HF_SHIELD_MAX 220.0f
#define HF_ARMOR_MAX 180.0f
#define HF_HULL_MAX 140.0f

void hf_world_init(hf_world *w, uint64_t seed) {
  // The whole struct, padding included: hf_world_hash reads every byte, so a
  // stray uninitialised byte would look like non-determinism.
  memset(w, 0, sizeof *w);

  w->seed = seed;
  hf_rng_seed(&w->rng, seed, 0x5eed1234u);
  w->tick = 0;
  w->time = 0.0f;

  w->ship = (hf_body){.x = 0.0f, .y = 0.0f, .rot = 0.0f};

  w->player = (hf_player){
      .shield = HF_SHIELD_MAX,
      .shield_max = HF_SHIELD_MAX,
      .armor = HF_ARMOR_MAX,
      .armor_max = HF_ARMOR_MAX,
      .hull = HF_HULL_MAX,
      .hull_max = HF_HULL_MAX,
      .flux = 0.0f,
      .level = 1,
      .xp = 0.0f,
      .xp_next = 12.0f,
  };
}

void hf_world_tick(hf_world *w) {
  w->tick++;
  w->time = (float)w->tick * HF_TICK_DT;

  const float t = w->time;

  // A slow drift so the camera parallax has something to reveal.
  w->ship.x = sinf(t * 0.31f) * 420.0f;
  w->ship.y = sinf(t * 0.47f + 1.1f) * 260.0f;
  w->ship.rot = sinf(t * 0.23f) * 0.6f;

  // The camera lags the ship, which is what sells the sense of mass.
  w->cam_x += (w->ship.x - w->cam_x) * 0.02f;
  w->cam_y += (w->ship.y - w->cam_y) * 0.02f;

  // Deterministic wear: every half second the ship takes a knock and bleeds a
  // little of it back. This exercises the RNG stream inside the tick so the
  // determinism test actually covers it.
  if (w->tick % 30 == 0) {
    hf_player *p = &w->player;
    const float hit = hf_rng_range(&w->rng, 2.0f, 9.0f);

    if (p->shield > 0.0f) {
      p->shield = fmaxf(0.0f, p->shield - hit);
    } else {
      p->armor = fmaxf(0.0f, p->armor - hit * 0.5f);
      p->hull = fmaxf(0.0f, p->hull - hit * 0.3f);
      // Once the hull is scarred the ship is "destroyed" for demo purposes
      // and rebuilds, so a long shot shows every bar state.
      if (p->hull <= 1.0f) {
        p->hull = p->hull_max;
        p->armor = p->armor_max;
        p->shield = p->shield_max;
        p->xp += 3.0f;
        if (p->xp >= p->xp_next) {
          p->xp -= p->xp_next;
          p->xp_next *= 1.25f;
          p->level++;
        }
      }
    }
    p->flux = 0.5f + 0.5f * sinf(t * 1.7f);
  }

  // Slow regeneration, so the bars are never static.
  w->player.shield = fminf(w->player.shield_max, w->player.shield + 6.0f * HF_TICK_DT);
}

uint64_t hf_world_hash(const hf_world *w) {
  const uint8_t *bytes = (const uint8_t *)w;
  uint64_t h = 1469598103934665603ULL; // FNV-1a offset basis
  for (size_t i = 0; i < sizeof *w; i++) {
    h ^= bytes[i];
    h *= 1099511628211ULL; // FNV prime
  }
  return h;
}
