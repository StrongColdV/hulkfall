// projectile.c — see projectile.h.
#include "projectile.h"

#include <math.h>
#include <string.h>

void hf_proj_pool_init(hf_proj_pool *p) { memset(p, 0, sizeof *p); }

void hf_proj_pool_clear(hf_proj_pool *p) {
  memset(p->items, 0, sizeof p->items);
  p->live = 0;
  p->cursor = 0;
}

// Which rounds leave something behind, and how often.
static int trail_period(uint8_t kind, uint8_t style) {
  if (kind == HF_PROJ_MISSILE) return 3;                                // exhaust
  if (style == HF_PROJ_STYLE_BLOOM) return 3;                           // plasma sheds light
  if (style == HF_PROJ_STYLE_ARC) return 3;                             // ion throws sparks
  if (kind == HF_PROJ_SHELL && style == HF_PROJ_STYLE_PLAIN) return 5;  // a shell drags smoke
  return 0;
}

// One round's contribution to the air behind it.
//
// Behind the round, along its own line of travel, so a trail is a trail and
// not a cloud centred on the round it came from.
static void emit_trail(hf_fx_pool *fx, hf_rng *rng, const hf_proj *b) {
  const float sp = sqrtf(b->vx * b->vx + b->vy * b->vy) + 1e-3f;
  const float ux = b->vx / sp, uy = b->vy / sp;
  const float x = b->x - ux * b->radius * 1.5f;
  const float y = b->y - uy * b->radius * 1.5f;

  if (b->kind == HF_PROJ_MISSILE) {
    hf_fx_smoke(fx, rng, x, y, 1, 6.0f, b->radius * 0.45f);
    hf_fx_sparks(fx, rng, x, y, -ux, -uy, 1, 24.0f, hf_rgba(255, 168, 84, 210));
  } else if (b->style == HF_PROJ_STYLE_BLOOM) {
    // The bolt's own colour, so a sunfire round leaves a hotter trail than a
    // plasma one without either of them being told what colour it is.
    hf_fx_sparks(fx, rng, x, y, -ux, -uy, 1, 18.0f, b->color);
  } else if (b->style == HF_PROJ_STYLE_ARC) {
    hf_fx_sparks(fx, rng, x, y, -ux, -uy, 1, 40.0f, hf_rgba(170, 215, 255, 220));
  } else {
    hf_fx_smoke(fx, rng, x, y, 1, 5.0f, b->radius * 0.5f);
  }
}

hf_proj *hf_proj_spawn(hf_proj_pool *p, const hf_proj *proto) {
  hf_proj *slot = &p->items[p->cursor];
  const bool was_alive = slot->alive;
  p->cursor = (p->cursor + 1) % HF_PROJ_MAX;

  *slot = *proto;
  slot->alive = true;
  slot->life_max = proto->life > 0.0f ? proto->life : 1.0f;
  // Start the tick's segment at the muzzle, so a round fired this tick still
  // sweeps from where it was born.
  slot->px = proto->x;
  slot->py = proto->y;
  if (!was_alive) p->live++;
  p->fired++;
  return slot;
}

void hf_proj_tick(hf_proj_pool *p, hf_fx_pool *fx, hf_rng *rng, float dt) {
  int live = 0;
  for (int i = 0; i < HF_PROJ_MAX; i++) {
    hf_proj *b = &p->items[i];
    if (!b->alive) continue;

    b->life -= dt;
    if (b->life <= 0.0f) {
      b->alive = false;
      continue;
    }
    b->px = b->x;
    b->py = b->y;
    // A round that drifts turns a little every tick, which is what makes
    // accuracy a question of range rather than a constant. The turn is applied
    // to the heading, keeping the speed, so a drifting round curves instead of
    // also slowing down.
    if (b->drift != 0.0f) {
      const float sp = sqrtf(b->vx * b->vx + b->vy * b->vy);
      if (sp > 1e-3f) {
        const float a = atan2f(b->vy, b->vx) + b->drift * dt;
        b->vx = cosf(a) * sp;
        b->vy = sinf(a) * sp;
      }
    }
    b->x += b->vx * dt;
    b->y += b->vy * dt;
    b->spin += dt * 9.0f;

    // What this round leaves behind. The phase comes from the pool slot rather
    // than from a per-round timer: a round keeps its slot for its whole life,
    // so `slot % n` gives each round its own cadence and the field never puffs
    // in unison. That matters more than it sounds — a whole salvo smoking on
    // the same tick reads as a stutter, not as four missiles.
    if (fx) {
      const int period = trail_period(b->kind, b->style);
      if (period > 0 && (i % period) == 0) emit_trail(fx, rng, b);
    }
    live++;
  }
  p->live = live;
}

// Steering is applied by the battle layer rather than here, because only it
// knows where the enemies are. See hf_battle_steer_projectiles().
