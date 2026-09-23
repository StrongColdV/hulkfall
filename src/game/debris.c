// debris.c — see debris.h.
#include "debris.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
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

// A torn edge, not a grid line.
//
// The mask is module membership and the modules are grid cells, so the break
// between a section and the hull it left was a staircase of cell borders: the
// user's words were "sections should not be square but follow the hull's
// geometry". The cut is now ragged — pixels of the chunk on its own boundary are
// dropped in places, and pixels of the neighbouring modules just across the line
// are kept in places — so the break is a tear rather than a cut.
//
// The noise is blocky, two pixels to a decision, because per-pixel noise at this
// scale reads as dithering along a straight line rather than as a tear: measured
// per pixel, seventeen pixels of the edge came away and the silhouette was still
// the grid. The hash is over the pixel's own coordinates, so the same hit tears
// the same way in every run and no RNG is involved.
static uint32_t tear_hash(int x, int y, uint32_t salt) {
  const uint32_t bx = (uint32_t)(x >> 1), by = (uint32_t)(y >> 1);
  uint32_t h = bx * 73856093u ^ by * 19349663u ^ salt * 83492791u;
  h ^= h >> 13;
  h *= 0x85ebca6bu;
  h ^= h >> 16;
  return h;
}

// How far this pixel is from the piece, in pixels, up to `max`. Zero means the
// pixel is the piece's own. Exported because the depth of a tear is a thing a
// test can measure and a picture cannot.
int hf_debris_chunk_distance(const hf_ship_design *d, const uint8_t *in_chunk, int px, int py, int max) {
  for (int ring = 0; ring <= max; ring++) {
    for (int dy = -ring; dy <= ring; dy++) {
      for (int dx = -ring; dx <= ring; dx++) {
        // Only the ring itself: the inside is a shorter distance and was
        // already checked.
        if (ring > 0 && abs(dx) != ring && abs(dy) != ring) continue;
        const int m = hf_ship_module_at_pixel(d, px + dx, py + dy);
        if (m >= 0 && m < HF_MOD_MAX && in_chunk[m]) return ring;
      }
    }
  }
  return max + 1;
}

// Whether a pixel of the piece's own body is kept: everything it owns, except
// where the tear took a bite out of the edge.
static bool tear_own_pixel(const hf_ship_design *d, const uint8_t *in_chunk, int px, int py) {
  const bool interior = hf_debris_chunk_distance(d, in_chunk, px, py, 0) == 0 &&
                        hf_debris_chunk_distance(d, in_chunk, px + 1, py, 0) == 0 &&
                        hf_debris_chunk_distance(d, in_chunk, px - 1, py, 0) == 0 &&
                        hf_debris_chunk_distance(d, in_chunk, px, py + 1, 0) == 0 &&
                        hf_debris_chunk_distance(d, in_chunk, px, py - 1, 0) == 0;
  if (interior) return true;
  return tear_hash(px, py, 0x51u) % 100u < 74u;
}

// Whether a pixel one step outside the piece is kept. It may only be kept where
// the pixel it hangs off was kept itself.
//
// This is the fix for "после разрушения секции остаются пиксели, оторванные от
// корпуса". Every fringe pixel used to be decided on its own roll, so the tear
// could — and regularly did — keep a pixel one or two steps out whose support had
// just been dropped, and the piece trailed flakes of hull through empty space.
// A tear flakes *outward from what is there*, so the chain is checked instead of
// assumed.
static bool tear_near_pixel(const hf_ship_design *d, const uint8_t *in_chunk, int px, int py) {
  if (tear_hash(px, py, 0x51u) % 100u >= 52u) return false;
  static const int dx[4] = {1, -1, 0, 0};
  static const int dy[4] = {0, 0, 1, -1};
  for (int k = 0; k < 4; k++) {
    const int nx = px + dx[k], ny = py + dy[k];
    if (hf_debris_chunk_distance(d, in_chunk, nx, ny, 0) != 0) continue;
    if (tear_own_pixel(d, in_chunk, nx, ny)) return true;
  }
  return false;
}

// Whether a pixel belongs to the piece. `px, py` are sprite coordinates.
bool hf_debris_chunk_keeps_pixel(const hf_ship_design *d, const uint8_t *in_chunk, int px, int py) {
  const int dist = hf_debris_chunk_distance(d, in_chunk, px, py, 2);
  if (dist > 2) return false;
  if (dist == 0) return tear_own_pixel(d, in_chunk, px, py);
  if (dist == 1) return tear_near_pixel(d, in_chunk, px, py);
  // Two steps out: the tip of a flake, and only where a kept pixel holds it.
  // Orthogonally, not diagonally — a pixel that touches its support at a corner
  // is a speck beside the piece rather than part of it.
  if (tear_hash(px, py, 0x51u) % 100u >= 22u) return false;
  static const int dx[4] = {1, -1, 0, 0};
  static const int dy[4] = {0, 0, 1, -1};
  for (int k = 0; k < 4; k++) {
    const int nx = px + dx[k], ny = py + dy[k];
    const int nd = hf_debris_chunk_distance(d, in_chunk, nx, ny, 1);
    if (nd == 0) {
      if (tear_own_pixel(d, in_chunk, nx, ny)) return true;
    } else if (nd == 1 && tear_near_pixel(d, in_chunk, nx, ny)) {
      return true;
    }
  }
  return false;
}

// Copies the chunk's own pixels out of a surface of the parent's artwork.
//
// Every pixel is looked up back to the module that owns it, so the copy keeps
// exactly the modules in this chunk and drops the neighbours — which is what
// makes two pieces from the same hull into two different shapes rather than
// two rectangles of the same wreck.
//
// `ox, oy` is where this surface starts inside the sprite: a chunk can be cut
// from the whole sprite or from a small rectangle read back for it, and the
// pixel coordinates in the chunk are always sprite coordinates.
static hf_sprite *cut_sprite_from_argb(SDL_Renderer *ren, const hf_ship_design *d, const hf_chunk *c,
                                       const SDL_Surface *argb, int ox, int oy) {
  if (!argb || c->pw <= 0 || c->ph <= 0) return NULL;

  SDL_Surface *out = SDL_CreateSurface(c->pw, c->ph, SDL_PIXELFORMAT_ARGB8888);
  if (!out) return NULL;
  SDL_FillSurfaceRect(out, NULL, 0);

  uint8_t in_chunk[HF_MOD_MAX];
  memset(in_chunk, 0, sizeof in_chunk);
  for (int i = 0; i < c->n_mods; i++) in_chunk[c->mods[i]] = 1;

  const uint8_t *src_px = (const uint8_t *)argb->pixels;
  uint8_t *dst_px = (uint8_t *)out->pixels;
  const int src_pitch = argb->pitch, dst_pitch = out->pitch;

  for (int y = 0; y < c->ph; y++) {
    for (int x = 0; x < c->pw; x++) {
      const int sx = c->px + x - ox, sy = c->py + y - oy;
      if (sx < 0 || sy < 0 || sx >= argb->w || sy >= argb->h) continue;
      if (!hf_debris_chunk_keeps_pixel(d, in_chunk, c->px + x, c->py + y)) continue;
      memcpy(dst_px + (size_t)y * (size_t)dst_pitch + (size_t)x * 4,
             src_px + (size_t)sy * (size_t)src_pitch + (size_t)sx * 4, 4);
    }
  }

  hf_sprite *sp = hf_sprite_new(ren, c->pw, c->ph);
  if (!sp) {
    SDL_DestroySurface(out);
    return NULL;
  }
  // Uploaded into the texture rather than wrapped in a sprite, and that is not
  // a shortcut. `hf_sprite_from_surface` keeps a *borrowed* pointer to the
  // surface it is given, and this one is freed on the next line: the sprite
  // would be left pointing at freed memory that the bridge reads back when the
  // renderer asks for this piece. That is the same bug the normal bake shipped
  // once and had to be dug out of, and it is invisible until the allocator
  // reuses the block.
  if (!SDL_UpdateTexture(sp->tex, NULL, out->pixels, out->pitch)) {
    hf_sprite_free(sp);
    SDL_DestroySurface(out);
    return NULL;
  }
  SDL_DestroySurface(out);

  // Fresh contour, so a piece of wreckage reads as a solid object exactly the
  // way the intact hull did.
  hf_sprite_outline(ren, sp, hf_shade(hf_faction_color(d->faction), 0.16f), HF_CONTOUR_PX);
  return sp;
}

// Reads a sprite back into a CPU surface. `roi` is the part wanted, in sprite
// pixels, or NULL for all of it.
//
// The rect matters: reading the whole render target is a 1600x900 copy, and a
// hull that is being shot apart loses a module several times a second. A chunk
// is large enough that the whole sprite is the honest thing to read; a knocked
// off plate is thirty pixels across, and reading the frame to get it would be
// the kind of cost that only shows up in a real fight.
//
// A sprite loaded from a PNG has no pixels to read back: its texture was made
// from a surface rather than rendered into, and the readback returns noise —
// which is exactly what a hull covered in noise looked like. The surface it was
// made from is the real artwork, so the rect comes straight out of that.
static SDL_Surface *read_sprite_argb(SDL_Renderer *ren, const hf_sprite *src, const SDL_Rect *roi) {
  if (!src) return NULL;
  SDL_Rect all = {0, 0, src->w, src->h};
  SDL_Rect want = all;
  if (roi) {
    if (!SDL_GetRectIntersection(roi, &all, &want) || want.w <= 0 || want.h <= 0) return NULL;
  }

  if (src->src) {
    const SDL_Surface *surf = src->src;
    const SDL_PixelFormatDetails *f = SDL_GetPixelFormatDetails(surf->format);
    if (!f || f->bytes_per_pixel != 4) return NULL;
    SDL_Surface *out = SDL_CreateSurface(want.w, want.h, SDL_PIXELFORMAT_ARGB8888);
    if (!out) return NULL;
    for (int y = 0; y < want.h; y++) {
      const uint8_t *row = (const uint8_t *)surf->pixels + (size_t)(want.y + y) * surf->pitch;
      uint32_t *dst = (uint32_t *)((uint8_t *)out->pixels + (size_t)y * out->pitch);
      for (int x = 0; x < want.w; x++) {
        uint8_t r, g, b, a;
        SDL_GetRGBA(((const uint32_t *)row)[want.x + x], f, NULL, &r, &g, &b, &a);
        dst[x] = SDL_MapRGBA(SDL_GetPixelFormatDetails(out->format), NULL, r, g, b, a);
      }
    }
    return out;
  }

  SDL_Texture *prev = SDL_GetRenderTarget(ren);
  if (!SDL_SetRenderTarget(ren, src->tex)) return NULL;
  SDL_Surface *part = SDL_RenderReadPixels(ren, &want);
  SDL_SetRenderTarget(ren, prev);
  if (!part) return NULL;

  SDL_Surface *argb = SDL_ConvertSurface(part, SDL_PIXELFORMAT_ARGB8888);
  SDL_DestroySurface(part);
  return argb;
}

static hf_sprite *cut_chunk_sprite(SDL_Renderer *ren, const hf_ship *parent, const hf_chunk *c) {
  const hf_ship_design *d = parent->design;
  if (!d) return NULL;
  SDL_Surface *argb = read_sprite_argb(ren, hf_ship_sprite(parent), NULL);
  if (!argb) return NULL;
  hf_sprite *sp = cut_sprite_from_argb(ren, d, c, argb, 0, 0);
  SDL_DestroySurface(argb);
  return sp;
}

// Puts a body in the world for a piece whose sprite has already been cut.
static bool spawn_body(hf_debris_pool *p, hf_fx_pool *fx, const hf_ship *parent, const hf_chunk *c, hf_sprite *sp,
                       float dirx, float diry, hf_rng *rng) {
  const hf_ship_design *d = parent->design;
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
  //
  // And it does not keep all of the parent's speed. It used to keep every unit
  // of it: a section off an enemy that was running at two hundred units a second
  // left at two hundred units a second and carried on at that speed for seconds,
  // which is the report "остовы врагов слишком быстро летают" — wreckage that
  // outruns the fight it came from. Coming apart costs a piece most of the
  // motion it had, because the break is what it is: the hull is no longer
  // pushing it. See HF_DEBRIS_INHERIT.
  const float len = sqrtf(ox * ox + oy * oy) + 1e-3f;
  const float mass = 0.55f + 0.45f * (float)c->n_mods / 12.0f;
  const float mass_k = 1.0f / (mass > 2.6f ? 2.6f : mass);
  const float kick = hf_rng_range(rng, 26.0f, 62.0f) * mass_k;

  // And the heavier the piece, the less of it the piece keeps. A plate is
  // carried along by the hull it was riveted to; a slab the size of a frigate's
  // stern stays where it was cut, because nothing is pushing it any more. This
  // is the second half of the answer to "на тебя летит половина корабля": the
  // first half is that a section this size is no longer one body at all (see
  // hf_debris_spawn_section), and this is what stops the pieces it does make
  // from travelling like the ship they came off.
  const float inherit = HF_DEBRIS_INHERIT * (1.0f - 0.55f * fminf(1.0f, (float)c->n_mods / 12.0f));
  b->vx = parent->vx * inherit + (ox / len) * kick + dirx * 26.0f * mass_k;
  b->vy = parent->vy * inherit + (oy / len) * kick + diry * 26.0f * mass_k;
  b->ang_vel = parent->ang_vel + hf_rng_spread(rng, 1.5f) * mass_k;

  b->burn = parent->burn > 0.5f ? parent->burn : 0.0f;
  b->life_max = b->life = hf_rng_range(rng, 7.0f, 15.0f);

  p->spawned++;
  if (fx) hf_fx_smoke(fx, rng, b->x, b->y, 3 + c->n_mods / 3, 14.0f, (float)c->n_mods * 0.5f + 3.0f);
  return true;
}

bool hf_debris_spawn_chunk(hf_debris_pool *p, SDL_Renderer *ren, hf_fx_pool *fx, const hf_ship *parent,
                           const hf_chunk *c, float dirx, float diry, hf_rng *rng) {
  if (!parent->design || c->n_mods <= 0) return false;
  hf_sprite *sp = cut_chunk_sprite(ren, parent, c);
  return spawn_body(p, fx, parent, c, sp, dirx, diry, rng);
}

// Splits a section along its longer grid axis.
//
// The parts are cut on the module grid rather than on the artwork, because the
// module grid is what the chunk is: a part takes whole modules, and the pixels
// between two parts are torn by the same rule that tears the section from the
// hull, so a slab's edge looks like every other broken edge in the game.
//
// Equal *counts* along the axis, not equal spans: a section whose modules bunch
// at one end would come apart into one big part and one sliver if the span were
// halved, and a sliver is a fleck, not a piece of hull.
int hf_debris_split_section(const hf_ship_design *d, const hf_chunk *c, hf_chunk *out, int max_out) {
  if (!d || !c || !out || max_out < 1) return 0;
  if (c->n_mods <= HF_SECTION_MAX_MODS || max_out == 1) {
    out[0] = *c;
    return 1;
  }

  // The axis to cut along: the one the section is longest in, in grid cells.
  int minx = 1 << 20, maxx = -(1 << 20), miny = 1 << 20, maxy = -(1 << 20);
  for (int i = 0; i < c->n_mods; i++) {
    const hf_module *m = &d->mods[c->mods[i]];
    if (m->gx < minx) minx = m->gx;
    if (m->gx > maxx) maxx = m->gx;
    if (m->gy < miny) miny = m->gy;
    if (m->gy > maxy) maxy = m->gy;
  }
  const bool along_x = (maxx - minx) >= (maxy - miny);

  int parts = (c->n_mods + HF_SECTION_MAX_MODS - 1) / HF_SECTION_MAX_MODS;
  if (parts > max_out) parts = max_out;
  if (parts < 2) parts = 2;

  // Order the modules along the cut axis, then hand out equal counts.
  uint8_t order[HF_MOD_MAX];
  const int n = c->n_mods < HF_MOD_MAX ? c->n_mods : HF_MOD_MAX;
  for (int i = 0; i < n; i++) order[i] = c->mods[i];
  for (int i = 1; i < n; i++) {
    const uint8_t key = order[i];
    const int kv = along_x ? d->mods[key].gx : d->mods[key].gy;
    int j = i - 1;
    while (j >= 0 && (along_x ? d->mods[order[j]].gx : d->mods[order[j]].gy) > kv) {
      order[j + 1] = order[j];
      j--;
    }
    order[j + 1] = key;
  }

  int wrote = 0;
  for (int k = 0; k < parts; k++) {
    // Ceiling division, so the first parts take the extra modules rather than
    // the last one carrying a remainder nobody looks at.
    const int lo = (k * n + parts - 1) / parts;
    const int hi = ((k + 1) * n + parts - 1) / parts;
    if (hi <= lo) continue;

    hf_chunk *o = &out[wrote];
    memset(o, 0, sizeof *o);
    int pminx = 1 << 20, pminy = 1 << 20, pmaxx = -(1 << 20), pmaxy = -(1 << 20);
    float sx = 0.0f, sy = 0.0f;
    for (int i = lo; i < hi; i++) {
      const uint8_t idx = order[i];
      const hf_module *m = &d->mods[idx];
      o->mods[o->n_mods++] = idx;
      o->hp += c->hp; // the section's own hit points, carried by each part
      sx += m->wx;
      sy += m->wy;
      if (m->px < pminx) pminx = m->px;
      if (m->py < pminy) pminy = m->py;
      if (m->px + m->pw > pmaxx) pmaxx = m->px + m->pw;
      if (m->py + m->ph > pmaxy) pmaxy = m->py + m->ph;
    }
    if (o->n_mods == 0) continue;
    o->local_x = sx / (float)o->n_mods;
    o->local_y = sy / (float)o->n_mods;

    // The same three-pixel margin the section itself gets, so a part keeps the
    // contour pixels that trace its own edge.
    const int margin = 3;
    o->px = pminx - margin < 0 ? 0 : pminx - margin;
    o->py = pminy - margin < 0 ? 0 : pminy - margin;
    int x1 = pmaxx + margin, y1 = pmaxy + margin;
    if (x1 > d->sprite_w) x1 = d->sprite_w;
    if (y1 > d->sprite_h) y1 = d->sprite_h;
    o->pw = x1 - o->px;
    o->ph = y1 - o->py;
    wrote++;
  }
  if (wrote == 0) {
    out[0] = *c;
    return 1;
  }
  return wrote;
}

int hf_debris_spawn_section(hf_debris_pool *p, SDL_Renderer *ren, hf_fx_pool *fx, const hf_ship *parent,
                            const hf_chunk *c, float dirx, float diry, hf_rng *rng) {
  const hf_ship_design *d = parent ? parent->design : NULL;
  if (!d || !c || c->n_mods <= 0) return 0;

  hf_chunk parts[HF_SECTION_PARTS];
  const int n = hf_debris_split_section(d, c, parts, HF_SECTION_PARTS);
  if (n <= 1) return hf_debris_spawn_chunk(p, ren, fx, parent, c, dirx, diry, rng) ? 1 : 0;

  // One readback for the whole section, not one per part.
  //
  // The readback is the expensive half of cutting a piece — it is a copy of the
  // entire hull sprite — and cutting a section into ten parts the obvious way
  // would read the whole artwork ten times in one tick, on the tick a capital
  // comes apart. The flake path already reads once and cuts many; this is the
  // same trick one size up.
  SDL_Surface *argb = read_sprite_argb(ren, hf_ship_sprite(parent), NULL);
  int made = 0;
  for (int k = 0; k < n; k++) {
    hf_sprite *sp = argb ? cut_sprite_from_argb(ren, d, &parts[k], argb, 0, 0) : NULL;
    if (!sp) {
      // No artwork to cut from: one body, made the ordinary way, rather than
      // nothing at all. Losing a section entirely is a worse answer than
      // showing it whole.
      if (made == 0 && argb == NULL) {
        if (hf_debris_spawn_chunk(p, ren, fx, parent, c, dirx, diry, rng)) made++;
      }
      continue;
    }
    if (spawn_body(p, fx, parent, &parts[k], sp, dirx, diry, rng)) made++;
  }
  if (argb) SDL_DestroySurface(argb);
  return made;
}

int hf_debris_spawn_flakes(hf_debris_pool *p, SDL_Renderer *ren, hf_fx_pool *fx, const hf_ship *parent,
                           const hf_flake *flakes, int n, float dirx, float diry, int budget, hf_rng *rng) {
  const hf_ship_design *d = parent ? parent->design : NULL;
  if (!d || !d->sprite || n <= 0 || budget <= 0) return 0;

  // One readback for the whole hit, over the smallest rectangle that holds
  // every flake worth a body. Modules knocked off in one burst are next to each
  // other, so this is a small rect and not a second full-sprite copy.
  int x0 = 1 << 20, y0 = 1 << 20, x1 = -1, y1 = -1;
  int worth = 0;
  for (int i = 0; i < n && worth < budget; i++) {
    const hf_flake *f = &flakes[i];
    if (f->pw < HF_FLAKE_MIN_PX || f->ph < HF_FLAKE_MIN_PX) continue;
    worth++;
    if (f->px < x0) x0 = f->px;
    if (f->py < y0) y0 = f->py;
    if (f->px + f->pw > x1) x1 = f->px + f->pw;
    if (f->py + f->ph > y1) y1 = f->py + f->ph;
  }
  if (worth == 0) return 0;

  SDL_Rect roi = {x0, y0, x1 - x0, y1 - y0};
  SDL_Surface *argb = read_sprite_argb(ren, d->sprite, &roi);
  if (!argb) return 0;

  // The surface holds the intersection of the rect asked for and the sprite, so
  // where it starts is not necessarily where the rect did.
  SDL_Rect all = {0, 0, d->sprite->w, d->sprite->h};
  SDL_Rect got = {0, 0, 0, 0};
  SDL_GetRectIntersection(&roi, &all, &got);

  int made = 0;
  for (int i = 0; i < n && made < budget; i++) {
    const hf_flake *f = &flakes[i];
    if (f->pw < HF_FLAKE_MIN_PX || f->ph < HF_FLAKE_MIN_PX) continue;

    // The plate as it was designed, not as it is now: the module died on this
    // hit, so its pixels are already a hole in the damaged copy of the sprite.
    // A piece of a ship has to look like the ship, not like the hole it left.
    hf_chunk c;
    memset(&c, 0, sizeof c);
    c.mods[0] = f->mod;
    c.n_mods = 1;
    c.local_x = f->local_x;
    c.local_y = f->local_y;
    c.px = f->px;
    c.py = f->py;
    c.pw = f->pw;
    c.ph = f->ph;

    hf_sprite *sp = cut_sprite_from_argb(ren, d, &c, argb, got.x, got.y);
    if (spawn_body(p, fx, parent, &c, sp, dirx, diry, rng)) made++;
  }

  SDL_DestroySurface(argb);
  return made;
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

    // Slower to come to rest than a spark, and slower than it used to be.
    //
    // Wreckage is heavy but it is not under thrust, and 0.45 let a piece that
    // left a running enemy keep most of two hundred units a second for the whole
    // of its life. At 0.9 the same piece has lost a third of its speed in the
    // first second and reads as a hulk tumbling to a stop rather than as one
    // being flung.
    const float k = 1.0f / (1.0f + 0.9f * dt);
    b->vx *= k;
    b->vy *= k;
    // The cap is applied here rather than where the pushes happen, because a
    // push is not the only thing that can move a body: two overlapping pieces
    // shove each other apart in hf_debris_collide, and that path used to be able
    // to leave something doing five hundred units a second with nothing in the
    // blast that explained it. One place, once a tick, is the invariant — see
    // HF_DEBRIS_MAX_SPEED.
    {
      const float sp2 = b->vx * b->vx + b->vy * b->vy;
      if (sp2 > HF_DEBRIS_MAX_SPEED * HF_DEBRIS_MAX_SPEED) {
        const float s = HF_DEBRIS_MAX_SPEED / sqrtf(sp2);
        b->vx *= s;
        b->vy *= s;
      }
    }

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

  // And the speed cap has the last word, because a collision is a push too.
  // Measured with the clamp only in the loop above, the fastest body in a run
  // was 422 against a cap of 420: two pieces squeezed apart between two ticks
  // can leave one of them above the ceiling for exactly one tick, which is one
  // frame of a piece of hull crossing the screen — the thing the cap exists to
  // stop. A second pass costs 384 comparisons and cannot be argued with.
  for (int i = 0; i < HF_DEBRIS_MAX; i++) {
    hf_debris *b = &p->items[i];
    if (!b->alive) continue;
    const float sp2 = b->vx * b->vx + b->vy * b->vy;
    if (sp2 > HF_DEBRIS_MAX_SPEED * HF_DEBRIS_MAX_SPEED) {
      const float s = HF_DEBRIS_MAX_SPEED / sqrtf(sp2);
      b->vx *= s;
      b->vy *= s;
    }
  }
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
