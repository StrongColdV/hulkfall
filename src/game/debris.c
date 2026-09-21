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
}
