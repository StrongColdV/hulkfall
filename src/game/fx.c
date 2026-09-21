// fx.c — see fx.h.
#include "fx.h"

#include <math.h>
#include <string.h>

void hf_fx_init(hf_fx_pool *p) {
  memset(p, 0, sizeof *p);
}

// Claims a slot, overwriting the oldest particle when the pool is saturated.
// Losing the oldest puff of smoke is always better than dropping the newest
// impact, which is the one the player is looking at.
static hf_fx *claim(hf_fx_pool *p) {
  hf_fx *f = &p->items[p->cursor];
  p->cursor = (p->cursor + 1) % HF_FX_MAX;
  if (!f->life) p->live++;
  return f;
}

void hf_fx_sparks(hf_fx_pool *p, hf_rng *rng, float x, float y, float dirx, float diry, int n, float speed,
                  SDL_FColor color) {
  for (int i = 0; i < n; i++) {
    hf_fx *f = claim(p);
    // A cone around the impact direction, not a full circle: sparks should
    // spray away from whatever was hit.
    const float a = atan2f(diry, dirx) + hf_rng_spread(rng, 0.85f);
    const float s = speed * hf_rng_range(rng, 0.35f, 1.25f);
    f->x = x;
    f->y = y;
    f->vx = cosf(a) * s;
    f->vy = sinf(a) * s;
    f->life_max = f->life = hf_rng_range(rng, 0.16f, 0.46f);
    f->size = hf_rng_range(rng, 1.0f, 2.4f);
    f->growth = -0.4f;
    f->drag = 2.6f;
    f->kind = HF_FX_SPARK;
    f->color = color;
  }
}

void hf_fx_smoke(hf_fx_pool *p, hf_rng *rng, float x, float y, int n, float speed, float size) {
  hf_fx_smoke_long(p, rng, x, y, n, speed, size, 1.0f);
}

void hf_fx_smoke_long(hf_fx_pool *p, hf_rng *rng, float x, float y, int n, float speed, float size, float life_mul) {
  for (int i = 0; i < n; i++) {
    hf_fx *f = claim(p);
    const float a = hf_rng_range(rng, 0.0f, 6.2831853f);
    const float s = speed * hf_rng_range(rng, 0.2f, 1.0f);
    f->x = x + hf_rng_spread(rng, size * 0.4f);
    f->y = y + hf_rng_spread(rng, size * 0.4f);
    f->vx = cosf(a) * s;
    f->vy = sinf(a) * s;
    f->life_max = f->life = hf_rng_range(rng, 0.9f, 2.4f) * life_mul;
    f->size = size * hf_rng_range(rng, 0.7f, 1.3f);
    f->growth = 2.2f; // smoke expands as it disperses
    f->drag = 0.7f;
    f->kind = HF_FX_SMOKE;
    const int g = hf_rng_int(rng, 40, 78);
    f->color = hf_rgba(g, (int)((float)g * 0.94f), (int)((float)g * 0.88f), 150);
  }
}

void hf_fx_blood(hf_fx_pool *p, hf_rng *rng, float x, float y, float dirx, float diry, int n, float speed,
                 bool glow) {
  for (int i = 0; i < n; i++) {
    hf_fx *f = claim(p);
    // A wide cone around the wound rather than a sphere: blood leaves a body
    // through the hole, not in every direction at once.
    const float a = atan2f(diry, dirx) + hf_rng_spread(rng, 1.25f);
    const float s = speed * hf_rng_range(rng, 0.25f, 1.30f);
    f->x = x + hf_rng_spread(rng, 2.0f);
    f->y = y + hf_rng_spread(rng, 2.0f);
    f->vx = cosf(a) * s;
    f->vy = sinf(a) * s;
    // Larger and longer-lived than a spark, because blood that vanishes as
    // fast as a spark reads as a spark. It has to hang and spread.
    f->life_max = f->life = hf_rng_range(rng, 0.55f, 1.70f);
    f->size = hf_rng_range(rng, 2.2f, 5.4f);
    f->growth = 1.6f; // it spreads as it flies
    // Heavy drag: blood decelerates hard and hangs, which is most of what
    // separates it from a spark.
    f->drag = 3.4f;
    f->kind = (uint8_t)(glow ? HF_FX_ICHOR : HF_FX_BLOOD);
    if (glow) {
      f->color = hf_rgba(255, 130, 150, 235);
    } else {
      // Brighter than blood actually is.
      //
      // The first version used a realistic dark red and it was invisible: dark
      // red on near-black space has almost no contrast, so a living ship being
      // torn apart looked like a ship being drilled. The colour is pushed
      // towards a wet arterial red for the same reason explosions in games are
      // more orange than fire.
      const int r = hf_rng_int(rng, 196, 246);
      f->color = hf_rgba(r, (int)((float)r * 0.15f), (int)((float)r * 0.20f), 238);
    }
  }
}

// The flash of a hit landing on a hull.
//
// Separate from the sparks because it does a different job: the sparks say
// what was hit and from which direction, and this says that it was hit at all.
// At the zoom the game is played at, a graze that throws three sparks and no
// light is easy to lose against a dark hull, and a hit the player cannot see
// is indistinguishable from a miss.
void hf_fx_impact(hf_fx_pool *p, hf_rng *rng, float x, float y, SDL_FColor color, float size) {
  hf_fx *f = claim(p);
  f->x = x;
  f->y = y;
  f->vx = f->vy = 0.0f;
  f->life_max = f->life = hf_rng_range(rng, 0.09f, 0.15f);
  f->size = size * hf_rng_range(rng, 0.85f, 1.15f);
  f->growth = 1.4f;
  f->drag = 0.0f;
  f->kind = HF_FX_FLASH;
  f->color = color;
}

void hf_hit_effects(hf_fx_pool *p, hf_rng *rng, bool flesh, bool shield_up, bool destroyed, float x, float y,
                    float dirx, float diry) {
  if (shield_up) {
    // A shield is a surface, not a wound: the spray comes back at the shooter.
    // The flash is the field lighting up rather than a hole being punched, so
    // it is wide and cool.
    hf_fx_impact(p, rng, x, y, hf_rgba(150, 225, 255, 225), destroyed ? 11.0f : 6.0f);
    if (flesh) {
      hf_fx_blood(p, rng, x, y, -dirx, -diry, 3, 70.0f, true);
    } else {
      hf_fx_sparks(p, rng, x, y, -dirx, -diry, 4, 90.0f, hf_rgba(140, 220, 255, 210));
    }
    return;
  }

  if (flesh) {
    // A graze still bleeds; a kill bleeds a great deal. The flash is red here
    // for the same reason the blood is: a wound has to read as a wound.
    hf_fx_impact(p, rng, x, y, hf_rgba(255, 120, 140, 220), destroyed ? 9.0f : 5.0f);
    const int n = destroyed ? 14 : 4;
    hf_fx_blood(p, rng, x, y, dirx, diry, n, destroyed ? 150.0f : 80.0f, false);
    if (destroyed && hf_rng_chance(rng, 0.4f)) hf_fx_blood(p, rng, x, y, dirx, diry, 3, 60.0f, true);
  } else {
    // Warm white at the point of contact, which is the colour of hot metal
    // rather than of fire: the fire comes later, if the module dies.
    hf_fx_impact(p, rng, x, y, hf_rgba(255, 238, 205, 235), destroyed ? 10.0f : 5.5f);
    const int n = destroyed ? 7 : 3;
    hf_fx_sparks(p, rng, x, y, dirx, diry, n, destroyed ? 150.0f : 90.0f, hf_rgba(255, 214, 150, 235));
    if (destroyed && hf_rng_chance(rng, 0.5f)) hf_fx_smoke(p, rng, x, y, 1, 14.0f, 4.0f);
  }
}

void hf_fx_mini_blast(hf_fx_pool *p, hf_rng *rng, float x, float y, float radius, bool flesh) {
  // The flash.
  {
    hf_fx *f = claim(p);
    f->x = x;
    f->y = y;
    f->vx = f->vy = 0.0f;
    f->life_max = f->life = 0.13f;
    f->size = radius * 0.55f;
    f->growth = 2.4f;
    f->drag = 0.0f;
    f->kind = HF_FX_FLASH;
    f->color = flesh ? hf_rgba(255, 150, 160, 220) : hf_rgba(255, 226, 176, 225);
  }

  // A short front, on the module's own radius: four fragments rather than a
  // ring's worth. This fires on every module a hull loses, and a hull under
  // sustained fire loses modules constantly — the blast that kills a ship can
  // afford to be generous, this one cannot. It is the difference between a
  // ship being chewed apart and the screen filling with light.
  {
    const int n = 4;
    const float phase = hf_rng_range(rng, 0.0f, 6.2831853f);
    for (int i = 0; i < n; i++) {
      hf_fx *f = claim(p);
      const float a = phase + 6.2831853f * (float)i / (float)n + hf_rng_spread(rng, 0.35f);
      const float s = radius * hf_rng_range(rng, 1.6f, 3.0f);
      f->x = x + cosf(a) * radius * 0.5f;
      f->y = y + sinf(a) * radius * 0.5f;
      f->vx = cosf(a) * s;
      f->vy = sinf(a) * s;
      f->life_max = f->life = hf_rng_range(rng, 0.18f, 0.42f);
      f->size = radius * 0.22f;
      f->growth = -0.5f;
      f->drag = 2.4f;
      f->kind = (uint8_t)(flesh ? HF_FX_BLOOD : HF_FX_EMBER);
      if (flesh) {
        const int rr = hf_rng_int(rng, 170, 230);
        f->color = hf_rgba(rr, (int)((float)rr * 0.16f), (int)((float)rr * 0.21f), 230);
      } else {
        f->color = hf_rgba(255, hf_rng_int(rng, 150, 215), 70, 235);
      }
    }
  }

  // A few fragments thrown outward, hot or wet depending on what came apart.
  const int n = 4 + (int)(radius * 0.12f);
  for (int i = 0; i < n; i++) {
    hf_fx *f = claim(p);
    const float a = hf_rng_range(rng, 0.0f, 6.2831853f);
    const float s = radius * hf_rng_range(rng, 1.2f, 3.4f);
    f->x = x;
    f->y = y;
    f->vx = cosf(a) * s;
    f->vy = sinf(a) * s;
    f->life_max = f->life = hf_rng_range(rng, 0.22f, 0.62f);
    f->size = hf_rng_range(rng, 1.0f, 2.6f);
    f->growth = -0.4f;
    f->drag = 2.2f;
    if (flesh) {
      f->kind = HF_FX_BLOOD;
      const int rr = hf_rng_int(rng, 170, 230);
      f->color = hf_rgba(rr, (int)((float)rr * 0.16f), (int)((float)rr * 0.21f), 230);
    } else {
      f->kind = HF_FX_EMBER;
      f->color = hf_rgba(255, hf_rng_int(rng, 140, 210), 70, 235);
    }
  }

  // A short puff that marks the wound, on built hulls only: a living one is
  // marked by the blood, and smoke on top of it would only obscure it.
  if (!flesh) hf_fx_smoke_long(p, rng, x, y, 2, radius * 0.5f, radius * 0.32f, 1.2f);
}

void hf_fx_ring(hf_fx_pool *p, hf_rng *rng, float x, float y, float radius, int n, float speed, SDL_FColor color,
                bool hot) {
  if (n < 3) n = 3;
  // The spacing is even and the jitter is small, because a ring is a shape:
  // too much randomness and it stops reading as a front and starts reading as
  // a second cloud.
  const float phase = hf_rng_range(rng, 0.0f, 6.2831853f);
  for (int i = 0; i < n; i++) {
    hf_fx *f = claim(p);
    const float a = phase + 6.2831853f * (float)i / (float)n + hf_rng_spread(rng, 0.22f);
    const float r = radius * hf_rng_range(rng, 0.82f, 1.15f);
    const float s = speed * hf_rng_range(rng, 0.75f, 1.25f);
    f->x = x + cosf(a) * r;
    f->y = y + sinf(a) * r;
    f->vx = cosf(a) * s;
    f->vy = sinf(a) * s;
    f->life_max = f->life = hf_rng_range(rng, 0.30f, 0.70f);
    // Small, and grown from the blast's radius rather than set to a fraction
    // of it: a fraction makes a capital's front a ring of cannonballs, and the
    // front is supposed to be lit debris, not boulders.
    f->size = (1.5f + radius * 0.07f) * hf_rng_range(rng, 0.7f, 1.3f);
    f->growth = hot ? -0.7f : 1.4f;
    f->drag = hot ? 1.9f : 1.1f;
    f->kind = (uint8_t)(hot ? HF_FX_EMBER : HF_FX_SMOKE);
    f->color = color;
  }
}

void hf_fx_bloom(hf_fx_pool *p, hf_rng *rng, float x, float y, float radius, SDL_FColor color, int layers) {
  if (layers < 1) layers = 1;
  if (layers > 4) layers = 4;
  for (int i = 0; i < layers; i++) {
    hf_fx *f = claim(p);
    const float k = 1.0f - 0.22f * (float)i;
    f->x = x + hf_rng_spread(rng, radius * 0.08f);
    f->y = y + hf_rng_spread(rng, radius * 0.08f);
    f->vx = f->vy = 0.0f;
    // Each layer is larger, dimmer and slower than the one inside it, which is
    // what turns a hard-edged disc into a falloff.
    f->life_max = f->life = 0.30f + 0.16f * (float)i;
    f->size = radius * k * 0.5f;
    f->growth = 1.5f + 0.9f * (float)i;
    f->drag = 0.0f;
    f->kind = HF_FX_FLASH;
    SDL_FColor c = color;
    c.a = color.a * (1.0f - 0.20f * (float)i);
    f->color = c;
  }
}

void hf_fx_blast(hf_fx_pool *p, hf_rng *rng, float x, float y, float radius, int strength) {
  if (strength < 1) strength = 1;
  // The blast is layered in the order the eye reads it: flash, front,
  // fragments, smoke. It used to be one puff, a spray of embers and a cloud,
  // which is why a shell going off and a module going off looked like the same
  // event at two sizes.
  const float r = radius < 4.0f ? 4.0f : radius;

  // 1. The core. Very short, very bright, and it does not move: this is the
  //    frame of the detonation itself.
  {
    hf_fx *f = claim(p);
    f->x = x;
    f->y = y;
    f->vx = f->vy = 0.0f;
    f->life_max = f->life = 0.09f + 0.02f * (float)strength;
    f->size = r * 0.75f;
    f->growth = 4.2f;
    f->drag = 0.0f;
    f->kind = HF_FX_FLASH;
    f->color = hf_rgba(255, 244, 214, 245);
  }

  // 2. The fireball behind the flash: bigger, warmer, slower to fade. Without
  //    it the light is gone in a tenth of a second and the explosion appears
  //    to have no size at all.
  {
    hf_fx *f = claim(p);
    f->x = x;
    f->y = y;
    f->vx = f->vy = 0.0f;
    f->life_max = f->life = 0.26f + 0.06f * (float)strength;
    f->size = r * 0.5f;
    f->growth = 2.5f;
    f->drag = 0.0f;
    f->kind = HF_FX_FLASH;
    f->color = hf_rgba(255, 176, 92, 190);
  }

  // 3. The front, thrown outward from the blast's own edge: this is what gives
  //    the explosion a radius, and it is why the edge moves. The count grows
  //    with the radius so a capital's front is a line rather than a dotted
  //    circle.
  {
    // The count is held near what the old single-puff blast threw, because a
    // hull coming apart is already the most expensive thing on the screen and
    // the layering is worth more than the volume: at this count the front is a
    // front, and at twice it the tick cost more than the picture gained.
    const int n = 5 + (int)(r * 0.10f);
    hf_fx_ring(p, rng, x, y, r * 0.55f, n, r * 2.4f, hf_rgba(255, hf_rng_int(rng, 150, 215), 80, 235), true);
  }

  // 4. Fragments: fast, streaking, gone in a third of a second. These carry
  //    the violence outward.
  for (int i = 0; i < strength * 3; i++) {
    hf_fx *f = claim(p);
    const float a = hf_rng_range(rng, 0.0f, 6.2831853f);
    const float s = r * hf_rng_range(rng, 3.4f, 7.5f);
    f->x = x + cosf(a) * r * 0.3f;
    f->y = y + sinf(a) * r * 0.3f;
    f->vx = cosf(a) * s;
    f->vy = sinf(a) * s;
    f->life_max = f->life = hf_rng_range(rng, 0.14f, 0.42f);
    f->size = hf_rng_range(rng, 1.0f, 2.2f);
    f->growth = -0.5f;
    f->drag = 2.8f;
    f->kind = HF_FX_SPARK;
    f->color = hf_rgba(255, hf_rng_int(rng, 200, 245), hf_rng_int(rng, 140, 200), 240);
  }

  // 5. Embers: hot, slower, and they hang about, which is what makes the site
  //    of an explosion look hot rather than merely bright.
  for (int i = 0; i < strength * 4; i++) {
    hf_fx *f = claim(p);
    const float a = hf_rng_range(rng, 0.0f, 6.2831853f);
    const float s = r * hf_rng_range(rng, 1.4f, 4.6f);
    f->x = x;
    f->y = y;
    f->vx = cosf(a) * s;
    f->vy = sinf(a) * s;
    f->life_max = f->life = hf_rng_range(rng, 0.3f, 1.1f);
    f->size = hf_rng_range(rng, 1.4f, 3.4f);
    f->growth = -0.6f;
    f->drag = 1.5f;
    f->kind = HF_FX_EMBER;
    f->color = hf_rgba(255, hf_rng_int(rng, 130, 205), 60, 235);
  }

  // 6. And the cloud it leaves behind, which has to outlive all of the above
  //    or the explosion leaves no trace of itself on the field. Two clouds:
  //    one that spreads with the front, and a thick slow one at the centre
  //    that is still there when the first has moved on.
  hf_fx_smoke_long(p, rng, x, y, strength * 2, r * 0.9f, r * 0.34f, 1.6f);
  hf_fx_smoke_long(p, rng, x, y, strength * 1, r * 0.35f, r * 0.5f, 2.1f);
}

void hf_fx_tick(hf_fx_pool *p, float dt) {
  int live = 0;
  for (int i = 0; i < HF_FX_MAX; i++) {
    hf_fx *f = &p->items[i];
    if (f->life <= 0.0f) continue;

    f->life -= dt;
    if (f->life <= 0.0f) {
      f->life = 0.0f;
      continue;
    }

    // Exponential drag keeps fast sparks from flying off screen forever while
    // leaving slow smoke almost unaffected.
    const float k = 1.0f / (1.0f + f->drag * dt);
    f->vx *= k;
    f->vy *= k;
    f->x += f->vx * dt;
    f->y += f->vy * dt;
    f->size += f->growth * dt;
    if (f->size < 0.4f) f->size = 0.4f;
    live++;
  }
  p->live = live;
}
