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
    f->growth = 1.3f; // smoke expands as it disperses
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
      f->size = radius * 0.15f;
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
    f->size = hf_rng_range(rng, 0.8f, 1.9f);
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
    f->size = (1.1f + radius * 0.045f) * hf_rng_range(rng, 0.7f, 1.3f);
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

  // How long the two light layers last, and how far they reach, both taken
  // from the blast's own radius rather than from `strength`.
  //
  // `strength` used to carry this, and it could not: it is an integer that
  // counts how many of each particle to throw, so the difference between a
  // module going off and an eighty-metre hull going off was 0.02 s of life per
  // point and nothing else. The radius already knows how big the thing was, and
  // it is continuous.
  //
  // Measured against the reference (docs/reference.md §3): a capital ship dying
  // there fills 72% of the frame with a fireball whose core is a warm white,
  // holds it for about three quarters of a second and takes another second and
  // a half to contract to an ember. The numbers below reach that for a hull
  // around a hundred units long and leave a small blast — a shell, a module —
  // as quick as it was, because at r = 5 they come out at 0.15 s and 0.44 s.
  // Slower in the radius than they were, because the radius itself got bigger:
  // a capital's fireball is now some four times the area it was, and the same
  // coefficients would have held a white core on screen for a second and a
  // half. The reference holds its near-white core for about three quarters of a
  // second and spends another second and a half contracting to an ember, and
  // that is what these two lines are fitted to — see docs/reference.md §3.
  const float core_life = 0.10f + 0.0032f * r;
  const float fire_life = 0.34f + 0.0075f * r;

  // 1. The core. Very short, very bright, and it does not move: this is the
  //    frame of the detonation itself.
  //
  //    It grows at a rate set by the radius too, which is the other half of
  //    "an explosion has a size": a fixed growth rate makes every blast in the
  //    game expand at the same speed and only start from a different place, so
  //    a hull going up looked like a shell going off, filmed closer.
  {
    hf_fx *f = claim(p);
    f->x = x;
    f->y = y;
    f->vx = f->vy = 0.0f;
    f->life_max = f->life = core_life;
    // A little bigger than it was, and that is the whole of "саму вспышку
    // взрыва немного увеличь": the round sparks below got smaller at the same
    // time, so the flash is now the biggest single thing in a blast and the
    // grain around it is finer than it was.
    f->size = r * 0.30f;
    f->growth = r * 0.40f;
    f->drag = 0.0f;
    f->kind = HF_FX_FLASH;
    f->color = hf_rgba(255, 244, 214, 245);
  }

  // 2. The fireball behind the flash: bigger, warmer, slower to fade. Without
  //    it the light is gone in a tenth of a second and the explosion appears
  //    to have no size at all.
  //
  //    It is the layer that has to outlast the flash by a wide margin, because
  //    it is the one the player is still looking at a second later, and it is
  //    the one that decides whether the site of the explosion reads as hot.
  //
  //    More than one of them, and this is the part that took looking at the
  //    reference to get right. A single expanding disc is a smooth circle, and
  //    a smooth circle is the one shape a fireball never is: the reference's is
  //    a lumpy, lobed, filamentary thing with holes in it, because what is
  //    burning is a hull that came apart and not a point. Three puffs at
  //    different offsets, sizes and rates, each drawn on top of the others, is
  //    the cheapest honest way to say that — the outline stops being a circle
  //    as soon as no two of them share a centre.
  {
    // A cloud rather than a fireball. It was one to three large discs, which is
    // the shape the player asked to stop seeing: a smooth bright circle growing
    // outward. The same light spread over two dozen small puffs has a torn
    // outline, holes in it, and something to look at while it fades.
    const int lobes = 6 + (int)(r * 0.22f);
    for (int i = 0; i < lobes; i++) {
      hf_fx *f = claim(p);
      // The first sits at the centre so the fireball never drifts off the ship
      // it came from; the rest are thrown around inside its own radius.
      const float a = hf_rng_range(rng, 0.0f, 6.2831853f);
      const float d = i == 0 ? 0.0f : r * hf_rng_range(rng, 0.18f, 0.55f);
      f->x = x + cosf(a) * d;
      f->y = y + sinf(a) * d;
      f->vx = f->vy = 0.0f;
      f->life_max = f->life = fire_life * (i == 0 ? 1.0f : hf_rng_range(rng, 0.72f, 1.05f));
      // Smaller than it was, and the fine layer below is what took the size.
      // "More small particles, fewer crude big effects" was the report, and the
      // measurement that decides it is the area of the largest bright blob in a
      // staged frame: three overlapping discs of r * 0.5 growing at r * 0.7 merge
      // into one smooth lobe the size of the ship that died.
      f->size = r * hf_rng_range(rng, 0.06f, 0.15f);
      f->growth = r * hf_rng_range(rng, 0.12f, 0.30f);
      f->drag = 0.0f;
      f->kind = HF_FX_FLASH;
      f->color = hf_rgba(255, hf_rng_int(rng, 158, 196), hf_rng_int(rng, 70, 108), 190);
    }
  }

  // 2a. The grain of it: many small hot flecks where there were three big
  //     discs. They are what the fireball is made of when it is looked at
  //     rather than glanced at, and each costs a particle rather than a
  //     texture.
  {
    // More of it: the fine layer is what carries the blast now that the big
    // discs are gone, so it gets the particles they gave up.
    const int n = 16 + (int)(r * 0.60f);
    for (int i = 0; i < n; i++) {
      hf_fx *f = claim(p);
      const float a = hf_rng_range(rng, 0.0f, 6.2831853f);
      const float d = r * hf_rng_range(rng, 0.05f, 0.62f);
      const float s = r * hf_rng_range(rng, 0.35f, 1.5f);
      f->x = x + cosf(a) * d;
      f->y = y + sinf(a) * d;
      f->vx = cosf(a) * s;
      f->vy = sinf(a) * s;
      f->life_max = f->life = fire_life * hf_rng_range(rng, 0.55f, 1.15f);
      f->size = hf_rng_range(rng, 0.7f, 1.7f);
      f->growth = 0.5f;
      f->drag = 1.1f;
      f->kind = HF_FX_EMBER;
      f->color = hf_rgba(255, hf_rng_int(rng, 150, 200), hf_rng_int(rng, 76, 124), 205);
    }
  }

  // 2b. And a third, dimmer and much longer still: the ember of the fireball.
  //     The reference's blast is still visibly glowing two seconds after it
  //     went off, contracting rather than merely fading, and two light layers
  //     that both die inside half a second leave nothing to contract.
  if (r >= 24.0f) {
    for (int i = 0; i < 4; i++) {
      hf_fx *f = claim(p);
      const float a = hf_rng_range(rng, 0.0f, 6.2831853f);
      const float d = i == 0 ? 0.0f : r * hf_rng_range(rng, 0.20f, 0.60f);
      f->x = x + cosf(a) * d;
      f->y = y + sinf(a) * d;
      f->vx = f->vy = 0.0f;
      f->life_max = f->life = fire_life * hf_rng_range(rng, 1.35f, 1.60f);
      // Smaller than it was. At r * 0.44 this was the largest round shape in
      // the game after the flash itself, and a round shape that outlives
      // everything else is a balloon rather than an explosion.
      f->size = r * hf_rng_range(rng, 0.10f, 0.18f);
      f->growth = r * hf_rng_range(rng, 0.08f, 0.16f);
      f->drag = 0.0f;
      f->kind = HF_FX_FLASH;
      f->color = hf_rgba(255, hf_rng_int(rng, 112, 140), 54, 150);
    }
  }

  // 2c. Chunks: hot pieces thrown clear, drawn as short streaks. They are what
  //     keeps a blast reading as *a thing that came apart* rather than as light:
  //     each is bigger than a spark, dimmer than the core, and gone in a third
  //     of a second, so the eye follows them out of the fireball.
  {
    const int n = 5 + (int)(r * 0.16f);
    for (int i = 0; i < n; i++) {
      hf_fx *f = claim(p);
      const float a = hf_rng_range(rng, 0.0f, 6.2831853f);
      const float sp = r * hf_rng_range(rng, 1.1f, 2.6f);
      f->x = x + cosf(a) * r * hf_rng_range(rng, 0.10f, 0.45f);
      f->y = y + sinf(a) * r * hf_rng_range(rng, 0.10f, 0.45f);
      f->vx = cosf(a) * sp;
      f->vy = sinf(a) * sp;
      f->life_max = f->life = fire_life * hf_rng_range(rng, 0.30f, 0.55f);
      f->size = hf_rng_range(rng, 1.6f, 3.4f);
      f->growth = 0.0f;
      f->drag = 1.8f;
      f->kind = HF_FX_EMBER;
      f->color = hf_rgba(255, hf_rng_int(rng, 170, 215), hf_rng_int(rng, 96, 150), 230);
    }
  }

  // 3. The front, thrown outward from the blast's own edge: this is what gives
  //    the explosion a radius, and it is why the edge moves.
  //
  //    It used to be `hf_fx_ring`, which places its sparks on a circle with
  //    almost no jitter because a ring is a shape. The user asked for the
  //    yellow circles to go, and this is what they were looking at: at a
  //    capital's radius that call draws twenty-four evenly spaced yellow dots
  //    on a perfect circle of their own, sitting inside the fireball, twice
  //    over — once from the ring and once from the embers that follow the same
  //    radius. An explosion has no edge you could draw with a compass.
  //
  //    So it is a spray now, and there are more of them than there were and
  //    each is smaller: the report that followed the yellow circles was "убери
  //    большие круглые искры, сделай больше небольших", and a spray of the same
  //    twenty dots at two and a half pixels each is still twenty dots. The speed
  //    still grows with the blast, so a capital's front still reaches further
  //    than a shell's.
  {
    const int n = 8 + (int)(r * 0.16f);
    for (int i = 0; i < n; i++) {
      hf_fx *f = claim(p);
      const float a = hf_rng_range(rng, 0.0f, 6.2831853f);
      // Thrown from anywhere in the outer half rather than from one radius:
      // a front that starts on a circle and stays on one is a ring again by
      // the time it is a second old.
      const float d = r * hf_rng_range(rng, 0.35f, 0.95f);
      const float speed = r * hf_rng_range(rng, 1.4f, 3.4f);
      f->x = x + cosf(a) * d;
      f->y = y + sinf(a) * d;
      f->vx = cosf(a) * speed;
      f->vy = sinf(a) * speed;
      f->life_max = f->life = hf_rng_range(rng, 0.22f, 0.55f);
      f->size = hf_rng_range(rng, 0.9f, 1.9f);
      f->growth = -0.5f;
      f->drag = 2.2f;
      f->kind = HF_FX_SPARK;
      f->color = hf_rgba(255, hf_rng_int(rng, 150, 215), 80, 235);
    }
  }

  // 4. Fragments: fast, streaking, gone in a third of a second. These carry
  //    the violence outward, and there are more of them than there were because
  //    they are what the eye reads as violence — the light itself is the flash.
  for (int i = 0; i < strength * 4; i++) {
    hf_fx *f = claim(p);
    const float a = hf_rng_range(rng, 0.0f, 6.2831853f);
    const float s = r * hf_rng_range(rng, 3.4f, 7.5f);
    f->x = x + cosf(a) * r * 0.3f;
    f->y = y + sinf(a) * r * 0.3f;
    f->vx = cosf(a) * s;
    f->vy = sinf(a) * s;
    f->life_max = f->life = hf_rng_range(rng, 0.14f, 0.42f);
    f->size = hf_rng_range(rng, 0.8f, 1.7f);
    f->growth = -0.5f;
    f->drag = 2.8f;
    f->kind = HF_FX_SPARK;
    f->color = hf_rgba(255, hf_rng_int(rng, 200, 245), hf_rng_int(rng, 140, 200), 240);
  }

  // 5. Embers: hot, slower, and they hang about, which is what makes the site
  //    of an explosion look hot rather than merely bright.
  //
  //    Where the "big round sparks" were. An ember is drawn as a dot, so its
  //    size is its diameter, and 3.4 was a seven-pixel ball of light thrown
  //    twenty times per point of strength: a heap of cannonballs around every
  //    blast. The same light is now spent on more and smaller dots.
  for (int i = 0; i < strength * 7; i++) {
    hf_fx *f = claim(p);
    const float a = hf_rng_range(rng, 0.0f, 6.2831853f);
    const float s = r * hf_rng_range(rng, 1.4f, 4.6f);
    f->x = x;
    f->y = y;
    f->vx = cosf(a) * s;
    f->vy = sinf(a) * s;
    f->life_max = f->life = hf_rng_range(rng, 0.3f, 1.1f);
    f->size = hf_rng_range(rng, 0.8f, 2.0f);
    f->growth = -0.6f;
    f->drag = 1.5f;
    f->kind = HF_FX_EMBER;
    f->color = hf_rgba(255, hf_rng_int(rng, 130, 205), 60, 235);
  }

  // 6. And the cloud it leaves behind, which has to outlive all of the above
  //    or the explosion leaves no trace of itself on the field. Two clouds:
  //    one that spreads with the front, and a thick slow one at the centre
  //    that is still there when the first has moved on.
  // Smaller and more numerous than they were: two big slow puffs per point of
  // strength made a cloud that covered a third of the frame and hid the fight
  // behind it, which is exactly the "crude big effect" the report named. Four
  // smaller ones read as smoke without becoming scenery.
  hf_fx_smoke_long(p, rng, x, y, strength * 4, r * 1.05f, r * 0.20f, 1.5f);
  hf_fx_smoke_long(p, rng, x, y, strength * 2, r * 0.40f, r * 0.28f, 1.9f);

  // 7. The lens star, on a blast big enough to earn one.
  //
  //    One per explosion and not one per lobe. The fireball above is three
  //    puffs, and a flare drawn from each of them is a pile of bars rather than
  //    a star — which is what the first attempt at this looked like. It is also
  //    why this is a particle with its own life rather than a branch inside the
  //    flash's drawing code: there is exactly one camera, so there is exactly
  //    one flare, and it has to be able to outlive the flash it belongs to.
  if (r >= HF_FX_FLARE_MIN) {
    hf_fx *f = claim(p);
    f->x = x;
    f->y = y;
    f->vx = f->vy = 0.0f;
    f->life_max = f->life = fire_life * 0.85f;
    // Smaller than the fireball it sits in and slower to grow, because the
    // renderers multiply this by three to get the streak's half length: a flare
    // sized like a fireball is a streak wider than the screen.
    f->size = r * 0.24f;
    f->growth = r * 0.08f;
    f->drag = 0.0f;
    f->kind = HF_FX_FLARE;
    f->color = hf_rgba(255, 240, 214, 235);
  }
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
