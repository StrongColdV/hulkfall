// debris.c — see debris.h.
#include "debris.h"

#include <math.h>
#include <string.h>

void hf_debris_pool_init(hf_debris_pool *p) { memset(p, 0, sizeof *p); }

void hf_debris_pool_free(hf_debris_pool *p, SDL_Renderer *ren) {
  (void)ren;
  for (int i = 0; i < HF_DEBRIS_MAX; i++) {
    if (p->items[i].sprite) hf_sprite_free(p->items[i].sprite);
    p->items[i].sprite = NULL;
  }
  p->live = 0;
}

// Frees a slot: the one with the least life remaining, which is the one
// closest to vanishing on its own anyway.
static hf_debris *claim(hf_debris_pool *p) {
  hf_debris *worst = NULL;
  for (int i = 0; i < HF_DEBRIS_MAX; i++) {
    hf_debris *b = &p->items[i];
    if (!b->alive) {
      b->alive = true;
      p->live++;
      return b;
    }
    if (!worst || b->life < worst->life) worst = b;
  }
  if (worst && worst->sprite) {
    hf_sprite_free(worst->sprite);
    worst->sprite = NULL;
  }
  if (worst) {
    memset(worst, 0, sizeof *worst);
    worst->alive = true;
  }
  return worst;
}

// Copies the chunk's own pixels out of the parent's artwork.
//
// Every pixel is looked up back to the module that owns it, so the copy keeps
// exactly the modules in this chunk and drops the neighbours — which is what
// makes two pieces from the same hull into two different shapes rather than
// two rectangles of the same wreck.
static hf_sprite *cut_chunk_sprite(SDL_Renderer *ren, const hf_ship *parent, const hf_chunk *c) {
  const hf_ship_design *d = parent->design;
  const hf_sprite *src = hf_ship_sprite(parent);
  if (!src || c->pw <= 0 || c->ph <= 0) return NULL;

  SDL_Texture *prev = SDL_GetRenderTarget(ren);
  if (!SDL_SetRenderTarget(ren, src->tex)) return NULL;
  SDL_Surface *full = SDL_RenderReadPixels(ren, NULL);
  SDL_SetRenderTarget(ren, prev);
  if (!full) return NULL;

  SDL_Surface *argb = SDL_ConvertSurface(full, SDL_PIXELFORMAT_ARGB8888);
  SDL_DestroySurface(full);
  if (!argb) return NULL;

  SDL_Surface *out = SDL_CreateSurface(c->pw, c->ph, SDL_PIXELFORMAT_ARGB8888);
  if (!out) {
    SDL_DestroySurface(argb);
    return NULL;
  }
  SDL_FillSurfaceRect(out, NULL, 0);

  uint8_t in_chunk[HF_MOD_MAX];
  memset(in_chunk, 0, sizeof in_chunk);
  for (int i = 0; i < c->n_mods; i++) in_chunk[c->mods[i]] = 1;

  const uint8_t *src_px = (const uint8_t *)argb->pixels;
  uint8_t *dst_px = (uint8_t *)out->pixels;
  const int src_pitch = argb->pitch, dst_pitch = out->pitch;

  for (int y = 0; y < c->ph; y++) {
    for (int x = 0; x < c->pw; x++) {
      const int sx = c->px + x, sy = c->py + y;
      if (sx < 0 || sy < 0 || sx >= argb->w || sy >= argb->h) continue;
      const int m = hf_ship_module_at_pixel(d, sx, sy);
      if (m < 0 || !in_chunk[m]) continue;
      memcpy(dst_px + (size_t)y * (size_t)dst_pitch + (size_t)x * 4,
             src_px + (size_t)sy * (size_t)src_pitch + (size_t)sx * 4, 4);
    }
  }

  hf_sprite *sp = hf_sprite_from_surface(ren, out);
  SDL_DestroySurface(argb);
  SDL_DestroySurface(out);
  if (!sp) return NULL;

  // Fresh contour, so a piece of wreckage reads as a solid object exactly the
  // way the intact hull did.
  hf_sprite_outline(ren, sp, hf_shade(hf_faction_color(d->faction), 0.16f), HF_CONTOUR_PX);
  return sp;
}

bool hf_debris_spawn_chunk(hf_debris_pool *p, SDL_Renderer *ren, hf_fx_pool *fx, const hf_ship *parent,
                           const hf_chunk *c, float dirx, float diry, hf_rng *rng) {
  const hf_ship_design *d = parent->design;
  if (!d || c->n_mods <= 0) return false;

  hf_sprite *sp = cut_chunk_sprite(ren, parent, c);
  if (!sp) return false;

  hf_debris *b = claim(p);
  if (!b) {
    hf_sprite_free(sp);
    return false;
  }

  // The chunk's centroid, rotated out of the parent's frame into the world.
  const float cr = cosf(parent->rot), sr = sinf(parent->rot);
  const float ox = c->local_x * cr - c->local_y * sr;
  const float oy = c->local_x * sr + c->local_y * cr;

  b->sprite = sp;
  b->world_per_px = d->world_per_px;
  b->n_mods = c->n_mods;
  b->x = parent->x + ox;
  b->y = parent->y + oy;
  b->rot = parent->rot;

  // Away from the hull, plus the parent's own motion, plus a shove along the
  // shot that did it. A heavy piece leaves slower than a light one, which is
  // what makes a big section read as massive.
  const float len = sqrtf(ox * ox + oy * oy) + 1e-3f;
  const float mass = 0.55f + 0.45f * (float)c->n_mods / 12.0f;
  const float mass_k = 1.0f / (mass > 2.6f ? 2.6f : mass);
  const float kick = hf_rng_range(rng, 26.0f, 62.0f) * mass_k;

  b->vx = parent->vx + (ox / len) * kick + dirx * 26.0f * mass_k;
  b->vy = parent->vy + (oy / len) * kick + diry * 26.0f * mass_k;
  b->ang_vel = parent->ang_vel + hf_rng_spread(rng, 1.5f) * mass_k;

  b->burn = parent->burn > 0.5f ? parent->burn : 0.0f;
  b->life_max = b->life = hf_rng_range(rng, 7.0f, 15.0f);

  p->spawned++;
  if (fx) hf_fx_smoke(fx, rng, b->x, b->y, 3 + c->n_mods / 3, 14.0f, (float)c->n_mods * 0.5f + 3.0f);
  return true;
}

void hf_debris_tick(hf_debris_pool *p, hf_fx_pool *fx, float dt, hf_rng *rng) {
  int live = 0;
  for (int i = 0; i < HF_DEBRIS_MAX; i++) {
    hf_debris *b = &p->items[i];
    if (!b->alive) continue;

    b->life -= dt;
    if (b->life <= 0.0f) {
      if (b->sprite) hf_sprite_free(b->sprite);
      b->sprite = NULL;
      b->alive = false;
      p->live--;
      p->expired++;
      continue;
    }

    const float k = 1.0f / (1.0f + 0.45f * dt);
    b->vx *= k;
    b->vy *= k;
    b->x += b->vx * dt;
    b->y += b->vy * dt;
    b->rot += b->ang_vel * dt;
    b->ang_vel *= 1.0f / (1.0f + 0.8f * dt);

    // Burning wreckage trails smoke and embers, which is most of what makes a
    // recent kill legible from across the screen.
    if (b->burn > 0.0f && fx) {
      b->emit += dt;
      if (b->emit >= 0.09f) {
        b->emit = 0.0f;
        const float size = 2.0f + 0.9f * (float)b->n_mods;
        hf_fx_smoke(fx, rng, b->x, b->y, 1, 9.0f, size);
        if (hf_rng_chance(rng, 0.5f)) {
          hf_fx *e = &fx->items[fx->cursor];
          fx->cursor = (fx->cursor + 1) % HF_FX_MAX;
          memset(e, 0, sizeof *e);
          e->x = b->x;
          e->y = b->y;
          e->vx = hf_rng_spread(rng, 8.0f);
          e->vy = hf_rng_spread(rng, 8.0f);
          e->life_max = e->life = hf_rng_range(rng, 0.4f, 1.0f);
          e->size = hf_rng_range(rng, 1.0f, 2.2f);
          e->growth = -0.3f;
          e->drag = 1.2f;
          e->kind = HF_FX_EMBER;
          e->color = hf_rgba(255, hf_rng_int(rng, 150, 210), 70, 225);
        }
      }
    }

    live++;
  }
  p->live = live;

  // After everything has moved, not before: a body that is pushed out of its
  // neighbour and then integrated would be pushed out of where it no longer is.
  hf_debris_collide(p, dt);
}

// ── the physics that makes a wreck a wreck ───────────────────────────────────

// A body's reach, in world units: the radius of the smallest circle that
// contains its artwork. The pieces are irregular, but this is the circle they
// are guaranteed to be inside, which is the right one for both a push and a
// collision — a piece can never be pushed for being somewhere it is not.
static float body_radius(const hf_debris *b) {
  if (!b->sprite) return 1.0f;
  const float w = (float)b->sprite->w * b->world_per_px;
  const float h = (float)b->sprite->h * b->world_per_px;
  const float r = 0.5f * sqrtf(w * w + h * h);
  return r < 1.0f ? 1.0f : r;
}

// Heavier pieces are slower to move, on the same scale the spawn uses so that a
// section behaves the same way whether it was just cut loose or hit by a later
// explosion.
static float body_mass_k(const hf_debris *b) {
  const float mass = 0.55f + 0.45f * (float)b->n_mods / 12.0f;
  return 1.0f / (mass > 2.6f ? 2.6f : mass);
}

// The long axis of the artwork, in world space, and its length.
//
// A piece of hull is not a disc: it is a plate with a long side and a short one,
// and which way that side lies is what decides how a passing wave turns it.
// Taken from the sprite's own aspect rather than stored, because the sprite is
// the only thing here that knows the shape.
static void body_axis(const hf_debris *b, float *ax, float *ay, float *len) {
  if (!b->sprite) {
    *ax = 1.0f;
    *ay = 0.0f;
    *len = 1.0f;
    return;
  }
  const float w = (float)b->sprite->w * b->world_per_px;
  const float h = (float)b->sprite->h * b->world_per_px;
  const float c = cosf(b->rot), s = sinf(b->rot);
  if (w >= h) {
    *ax = c;
    *ay = s;
    *len = w;
  } else {
    *ax = -s;
    *ay = c;
    *len = h;
  }
  if (*len < 1.0f) *len = 1.0f;
}

// One impulse, from a point, on one body.
//
// `nx, ny` is the direction the push travels and `mag` is the velocity a body of
// unit mass would gain at the point of the blast. `wn` and `wf` are the weights
// at the near and far ends of the body's long axis, both 0..1, and the whole
// reason they are passed separately is the spin: a plank struck by a wave does
// not turn because the wave pushes it, but because it reaches one end before the
// other.
static void apply_push(hf_debris *b, float nx, float ny, float mag, float wn, float wf) {
  const float mk = body_mass_k(b);
  b->vx += nx * mag * mk;
  b->vy += ny * mag * mk;

  // Rod, torque about its centre, moment of inertia m*L^2/12: the near end
  // gains (wn - wf) * mag more than the far one, over a lever of L/2.
  //
  //   torque = (L/2) * (wn - wf) * mag * (axis x push)
  //   ang_acc = torque / I  =  6 * (wn - wf) * mag * cross / (mass * L)
  //
  // with `mass` in the same units as the velocity gain, which is what the
  // mass_k above already normalises away. The cross product is what makes the
  // end that is pushed harder swing away rather than towards.
  float ax, ay, len;
  body_axis(b, &ax, &ay, &len);
  const float cross = ax * ny - ay * nx;
  if (cross != 0.0f) {
    const float mass = mk > 0.0f ? 1.0f / mk : 1.0f;
    b->ang_vel += 6.0f * (wn - wf) * mag * cross / (mass * len);
  }
}

// The weights at the two ends of a body's long axis, from a blast at (x, y).
static void end_weights(const hf_debris *b, float x, float y, float radius, float *wn, float *wf) {
  float ax, ay, len;
  body_axis(b, &ax, &ay, &len);
  const float half = len * 0.5f;
  const float ex = b->x - x, ey = b->y - y;

  const float dnx = ex + ax * half, dny = ey + ay * half;
  const float dfx = ex - ax * half, dfy = ey - ay * half;
  const float dn = sqrtf(dnx * dnx + dny * dny);
  const float df = sqrtf(dfx * dfx + dfy * dfy);

  // Away from the blast, so a piece with the blast beside it is pushed along its
  // own length and barely turns; one with the blast off its beam is pushed broad
  // side on and turns hard.
  const float inv = 1.0f / radius;
  *wn = 1.0f - dn * inv;
  *wf = 1.0f - df * inv;
  if (*wn < 0.0f) *wn = 0.0f;
  if (*wf < 0.0f) *wf = 0.0f;
}

void hf_debris_shock(hf_debris_pool *p, float x, float y, float lo, float hi, float push, float max_radius) {
  if (max_radius <= 0.0f) return;
  for (int i = 0; i < HF_DEBRIS_MAX; i++) {
    hf_debris *b = &p->items[i];
    if (!b->alive) continue;
    const float dx = b->x - x, dy = b->y - y;
    const float d = sqrtf(dx * dx + dy * dy);
    // The swept test, the same one the hulls are struck by: between where the
    // front was and where it is now.
    if (d < lo || d > hi) continue;

    const float inv = d > 1e-3f ? 1.0f / d : 0.0f;
    const float nx = d > 1e-3f ? dx * inv : 1.0f;
    const float ny = d > 1e-3f ? dy * inv : 0.0f;
    const float falloff = 1.0f - d / max_radius;
    if (falloff <= 0.0f) continue;

    float wn = 0.0f, wf = 0.0f;
    end_weights(b, x, y, max_radius, &wn, &wf);
    apply_push(b, nx, ny, push * falloff, wn, wf);
  }
}

void hf_debris_blast(hf_debris_pool *p, float x, float y, float radius, float push) {
  if (radius <= 0.0f) return;
  for (int i = 0; i < HF_DEBRIS_MAX; i++) {
    hf_debris *b = &p->items[i];
    if (!b->alive) continue;
    const float dx = b->x - x, dy = b->y - y;
    const float d = sqrtf(dx * dx + dy * dy);
    if (d >= radius) continue;

    const float inv = d > 1e-3f ? 1.0f / d : 0.0f;
    const float nx = d > 1e-3f ? dx * inv : 1.0f;
    const float ny = d > 1e-3f ? dy * inv : 0.0f;
    // Squared, because a blast at a point falls off faster than a front does.
    // Square root of the usual because the near half should be thrown much
    // harder than the far half rather than a little.
    float falloff = 1.0f - d / radius;
    falloff *= falloff;

    float wn = 0.0f, wf = 0.0f;
    end_weights(b, x, y, radius, &wn, &wf);
    apply_push(b, nx, ny, push * falloff, wn, wf);
  }
}

void hf_debris_collide(hf_debris_pool *p, float dt) {
  (void)dt;
  // The live ones, in slot order, so the result depends only on the pool and not
  // on anything that happened to be where in memory.
  int live[HF_DEBRIS_MAX];
  int n = 0;
  for (int i = 0; i < HF_DEBRIS_MAX; i++) {
    if (p->items[i].alive) live[n++] = i;
  }
  if (n < 2) return;

  // A heap of wreckage settles, so the resolve is close to inelastic. Elastic
  // pieces bouncing off each other for ever is the one thing that looks less
  // like debris than pieces passing through each other.
  const float restitution = 0.18f;

  for (int a = 0; a < n; a++) {
    hf_debris *ea = &p->items[live[a]];
    const float ra = body_radius(ea);
    for (int c = a + 1; c < n; c++) {
      hf_debris *eb = &p->items[live[c]];
      const float rc = body_radius(eb);
      const float reach = ra + rc;
      float dx = eb->x - ea->x, dy = eb->y - ea->y;
      const float d2 = dx * dx + dy * dy;
      if (d2 >= reach * reach) continue;

      float d = sqrtf(d2);
      if (d < 1e-3f) {
        // Exactly on top of each other. The direction comes from the two slot
        // numbers, so it is arbitrary but reproducible.
        const float ang = (float)((live[a] * 7 + live[c] * 13) % 360) * 0.017453292f;
        dx = cosf(ang);
        dy = sinf(ang);
        d = 1.0f;
      }
      const float nx = dx / d, ny = dy / d;

      // Split by mass, so a heavy section barely notices a plate of armour.
      const float ma = 1.0f / body_mass_k(ea);
      const float mb = 1.0f / body_mass_k(eb);
      const float share_a = mb / (ma + mb);
      const float share_b = ma / (ma + mb);

      const float overlap = reach - d;
      // Most of the overlap per tick, not all of it: resolving every pair
      // completely is what turns a heap into a popcorn machine.
      const float fix = overlap * 0.6f;
      ea->x -= nx * fix * share_a;
      ea->y -= ny * fix * share_a;
      eb->x += nx * fix * share_b;
      eb->y += ny * fix * share_b;

      const float rvx = eb->vx - ea->vx, rvy = eb->vy - ea->vy;
      const float closing = rvx * nx + rvy * ny;
      if (closing < 0.0f) {
        const float j = -(1.0f + restitution) * closing;
        ea->vx -= nx * j * share_a;
        ea->vy -= ny * j * share_a;
        eb->vx += nx * j * share_b;
        eb->vy += ny * j * share_b;
        // A glancing contact spins them: the surfaces scrape past each other
        // rather than meeting head on.
        const float tangent = rvx * -ny + rvy * nx;
        const float scrape = tangent * 0.02f;
        ea->ang_vel -= scrape;
        eb->ang_vel += scrape;
      }
    }
  }
}
