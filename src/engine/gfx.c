// gfx.c — see gfx.h.
#include "gfx.h"

#include <stdio.h>
#include <stdlib.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdlib.h>

#include "png.h"

// ── colour helpers ───────────────────────────────────────────────────────────

SDL_FColor hf_rgb(int r, int g, int b) { return hf_rgba(r, g, b, 255); }

SDL_FColor hf_rgba(int r, int g, int b, int a) {
  return (SDL_FColor){r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f};
}

SDL_FColor hf_shade(SDL_FColor c, float k) { return (SDL_FColor){c.r * k, c.g * k, c.b * k, c.a}; }

SDL_FColor hf_with_alpha(SDL_FColor c, float a) { return (SDL_FColor){c.r, c.g, c.b, a}; }

// ── context ──────────────────────────────────────────────────────────────────

// How many contexts are up at once.
//
// SDL is initialized per context and torn down only when the last one goes.
// `SDL_Quit` is not a decrement: it shuts the whole library down, renderers and
// windows included, so a second context stopping used to destroy the first
// one's renderer. The check harness starts a bridge per drill and keeps the
// main one running across them, so from the first drill onward that renderer
// was dead — and the sprite read that proves the pixel path failed with
// "Parameter 'renderer' is invalid" on a line nobody read. A proof that fails
// quietly is worse than no proof, because it is believed.
static int hf_gfx_live;

bool hf_gfx_init(hf_gfx *g, const char *title, int w, int h, bool headless) {
  *g = (hf_gfx){0};
  g->w = w;
  g->h = h;
  g->headless = headless;

  // The hint has to be in place before the video subsystem starts, otherwise
  // a headless run would still try to open a window on the desktop.
  if (headless) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    // Belt and braces: some SDL paths consult the environment directly.
    SDL_setenv_unsafe("SDL_VIDEODRIVER", "dummy", 1);
  }

  if (!SDL_Init(SDL_INIT_VIDEO)) {
    fprintf(stderr, "hulkfall: SDL_Init failed: %s\n", SDL_GetError());
    return false;
  }
  hf_gfx_live++;

  const SDL_WindowFlags flags = headless ? SDL_WINDOW_HIDDEN : SDL_WINDOW_RESIZABLE;
  g->win = SDL_CreateWindow(title, w, h, flags);
  if (!g->win) {
    fprintf(stderr, "hulkfall: window failed: %s\n", SDL_GetError());
    return false;
  }

  g->ren = SDL_CreateRenderer(g->win, NULL);
  if (!g->ren) {
    fprintf(stderr, "hulkfall: renderer failed: %s\n", SDL_GetError());
    return false;
  }
  if (!headless) SDL_SetRenderVSync(g->ren, 1);

  SDL_SetRenderDrawBlendMode(g->ren, SDL_BLENDMODE_BLEND);

  // Two font sizes cover the whole interface: dense readouts and headers.
  g->font = hf_font_bake(g->ren, 1);
  g->font_big = hf_font_bake(g->ren, 2);
  if (!g->font || !g->font_big) {
    fprintf(stderr, "hulkfall: font bake failed\n");
    return false;
  }

  SDL_Log("hulkfall: video=%s render=%s %dx%d", SDL_GetCurrentVideoDriver(),
          SDL_GetStringProperty(SDL_GetRendererProperties(g->ren), SDL_PROP_RENDERER_NAME_STRING, "?"), w, h);
  return true;
}

const char *hf_gfx_render_driver(const hf_gfx *g) {
  if (!g || !g->ren) return "none";
  return SDL_GetStringProperty(SDL_GetRendererProperties(g->ren), SDL_PROP_RENDERER_NAME_STRING, "?");
}

void hf_gfx_free(hf_gfx *g) {
  if (g->font) hf_font_free(g->font);
  if (g->font_big) hf_font_free(g->font_big);
  if (g->ren) SDL_DestroyRenderer(g->ren);
  if (g->win) SDL_DestroyWindow(g->win);
  if (hf_gfx_live > 0) hf_gfx_live--;
  if (hf_gfx_live == 0) SDL_Quit();
  *g = (hf_gfx){0};
}

void hf_gfx_begin(hf_gfx *g, SDL_FColor clear) {
  SDL_SetRenderTarget(g->ren, NULL);
  SDL_SetRenderDrawBlendMode(g->ren, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColorFloat(g->ren, clear.r, clear.g, clear.b, clear.a);
  SDL_RenderClear(g->ren);
  SDL_SetRenderDrawBlendMode(g->ren, SDL_BLENDMODE_BLEND);
}

void hf_gfx_end(hf_gfx *g) { SDL_RenderPresent(g->ren); }

bool hf_gfx_screenshot(hf_gfx *g, const char *path) {
  SDL_Surface *shot = SDL_RenderReadPixels(g->ren, NULL);
  if (!shot) {
    fprintf(stderr, "hulkfall: screenshot read failed: %s\n", SDL_GetError());
    return false;
  }
  const bool ok = hf_png_save(path, shot);
  SDL_DestroySurface(shot);
  return ok;
}

// ── primitives ───────────────────────────────────────────────────────────────

void hf_blend(SDL_Renderer *ren, SDL_BlendMode mode) { SDL_SetRenderDrawBlendMode(ren, mode); }

void hf_fill_rect(SDL_Renderer *ren, SDL_FRect r, SDL_FColor c) {
  SDL_SetRenderDrawColorFloat(ren, c.r, c.g, c.b, c.a);
  SDL_RenderFillRect(ren, &r);
}

void hf_rect_outline(SDL_Renderer *ren, SDL_FRect r, float t, SDL_FColor c) {
  SDL_SetRenderDrawColorFloat(ren, c.r, c.g, c.b, c.a);
  SDL_FRect top = {r.x, r.y, r.w, t};
  SDL_FRect bot = {r.x, r.y + r.h - t, r.w, t};
  SDL_FRect lft = {r.x, r.y + t, t, r.h - 2 * t};
  SDL_FRect rgt = {r.x + r.w - t, r.y + t, t, r.h - 2 * t};
  SDL_RenderFillRect(ren, &top);
  SDL_RenderFillRect(ren, &bot);
  SDL_RenderFillRect(ren, &lft);
  SDL_RenderFillRect(ren, &rgt);
}

void hf_line(SDL_Renderer *ren, float x0, float y0, float x1, float y1, SDL_FColor c) {
#ifdef HF_PROFILE
  extern long hf_prof_lines;
  hf_prof_lines++;
#endif
  SDL_SetRenderDrawColorFloat(ren, c.r, c.g, c.b, c.a);
  SDL_RenderLine(ren, x0, y0, x1, y1);
}

void hf_fan(SDL_Renderer *ren, const SDL_FPoint *pts, const SDL_FColor *cols, int n, SDL_FColor center) {
  if (n < 3 || n > 62) return;
  float cx = 0, cy = 0;
  for (int i = 0; i < n; i++) {
    cx += pts[i].x;
    cy += pts[i].y;
  }
  hf_fan_at(ren, (SDL_FPoint){cx / (float)n, cy / (float)n}, center, pts, cols, n);
}

void hf_fan_at(SDL_Renderer *ren, SDL_FPoint hub, SDL_FColor hub_col, const SDL_FPoint *pts, const SDL_FColor *cols,
               int n) {
  if (n < 3 || n > 62) return;
#ifdef HF_PROFILE
  extern long hf_prof_fans, hf_prof_tris;
  hf_prof_fans++;
  hf_prof_tris += n;
#endif

  SDL_Vertex v[64];
  int idx[3 * 64];

  // Vertex 0 is the hub the whole fan shares. Placing it by hand rather than
  // at the centroid is what lets a blob be aimed: a bright hub with a
  // transparent ring downstream reads as a plume instead of a lamp.
  v[0].position = hub;
  v[0].color = hub_col;
  v[0].tex_coord.x = v[0].tex_coord.y = 0;

  for (int i = 0; i < n; i++) {
    v[i + 1].position = pts[i];
    v[i + 1].color = cols ? cols[i] : hub_col;
    v[i + 1].tex_coord.x = v[i + 1].tex_coord.y = 0;
  }

  for (int i = 0; i < n; i++) {
    idx[3 * i + 0] = 0;
    idx[3 * i + 1] = i + 1;
    idx[3 * i + 2] = (i + 1) % n + 1;
  }

  SDL_RenderGeometry(ren, NULL, v, n + 1, idx, n * 3);
}

void hf_poly_flat(SDL_Renderer *ren, const SDL_FPoint *pts, int n, SDL_FColor c) {
  if (n < 3 || n > 62) return;

  SDL_Vertex v[64];
  int idx[3 * 64];
  for (int i = 0; i < n; i++) {
    v[i].position = pts[i];
    v[i].color = c;
    v[i].tex_coord.x = v[i].tex_coord.y = 0;
  }
  for (int i = 1; i + 1 < n; i++) {
    idx[3 * (i - 1) + 0] = 0;
    idx[3 * (i - 1) + 1] = i;
    idx[3 * (i - 1) + 2] = i + 1;
  }
  SDL_RenderGeometry(ren, NULL, v, n, idx, (n - 2) * 3);
}

void hf_grad_rect(SDL_Renderer *ren, SDL_FRect r, SDL_FColor tl, SDL_FColor tr, SDL_FColor br, SDL_FColor bl) {
  SDL_Vertex v[4];
  const SDL_FPoint pos[4] = {{r.x, r.y}, {r.x + r.w, r.y}, {r.x + r.w, r.y + r.h}, {r.x, r.y + r.h}};
  const SDL_FColor col[4] = {tl, tr, br, bl};
  for (int i = 0; i < 4; i++) {
    v[i].position = pos[i];
    v[i].color = col[i];
    v[i].tex_coord.x = v[i].tex_coord.y = 0;
  }
  const int idx[6] = {0, 1, 2, 0, 2, 3};
  SDL_RenderGeometry(ren, NULL, v, 4, idx, 6);
}

void hf_blob(SDL_Renderer *ren, float cx, float cy, float r, SDL_FColor core, SDL_FColor edge, int seg) {
  if (seg < 3) seg = 3;
  if (seg > 30) seg = 30;
  SDL_FPoint pts[30];
  SDL_FColor cols[30];
  for (int i = 0; i < seg; i++) {
    const float a = 6.2831853f * (float)i / (float)seg;
    pts[i].x = cx + cosf(a) * r;
    pts[i].y = cy + sinf(a) * r;
    cols[i] = edge;
  }
  hf_fan(ren, pts, cols, seg, core);
}

void hf_lit_poly(SDL_Renderer *ren, const SDL_FPoint *pts, int n, SDL_FColor base, float lx, float ly) {
  if (n < 3 || n > 62) return;

  float cx = 0.0f, cy = 0.0f;
  for (int i = 0; i < n; i++) {
    cx += pts[i].x;
    cy += pts[i].y;
  }
  cx /= (float)n;
  cy /= (float)n;

  // Normalise the light direction so the caller can pass any convenient vector.
  const float ll = sqrtf(lx * lx + ly * ly);
  if (ll > 1e-5f) {
    lx /= ll;
    ly /= ll;
  }

  SDL_FColor cols[64];
  for (int i = 0; i < n; i++) {
    float dx = pts[i].x - cx, dy = pts[i].y - cy;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 1e-4f) len = 1e-4f;
    const float d = (dx / len) * lx + (dy / len) * ly;
    // A wide range on purpose: a narrow one produces the flat, sticker-like
    // hull that ships in this style must not look like.
    cols[i] = hf_shade(base, 0.56f + 0.64f * (d * 0.5f + 0.5f));
  }

  // The hub sits slightly towards the light so the bright side of the gradient
  // is not dead centre.
  const SDL_FPoint hub = {cx + lx * 4.0f, cy + ly * 4.0f};
  hf_fan_at(ren, hub, hf_shade(base, 1.10f), pts, cols, n);
}

void hf_plume(SDL_Renderer *ren, float hx, float hy, float ax, float ay, float len, float half_width,
              SDL_FColor core, int seg) {
  if (seg < 3) seg = 3;
  if (seg > 28) seg = 28;
  const float px = -ay, py = ax; // perpendicular to the thrust axis
  const float mx = hx + ax * len * 0.5f;
  const float my = hy + ay * len * 0.5f;

  SDL_FPoint pts[28];
  SDL_FColor cols[28];
  const SDL_FColor clear = {core.r, core.g, core.b, 0.0f};
  for (int i = 0; i < seg; i++) {
    const float a = 6.2831853f * (float)i / (float)seg;
    const float along = cosf(a) * len;
    const float across = sinf(a) * half_width * 2.0f;
    pts[i].x = mx + ax * along * 0.5f + px * across;
    pts[i].y = my + ay * along * 0.5f + py * across;
    cols[i] = clear;
  }
  hf_fan_at(ren, (SDL_FPoint){hx, hy}, core, pts, cols, seg);
}

void hf_panel(SDL_Renderer *ren, SDL_FRect r, SDL_FColor fill, SDL_FColor border) {
  hf_fill_rect(ren, r, fill);
  hf_rect_outline(ren, r, 1.0f, border);

  // Corner ticks: four short strokes that make a plain box read as an
  // instrument panel rather than a rectangle.
  const float t = 5.0f;
  const SDL_FColor tick = hf_shade(border, 1.35f);
  hf_fill_rect(ren, (SDL_FRect){r.x, r.y, t, 2}, tick);
  hf_fill_rect(ren, (SDL_FRect){r.x, r.y, 2, t}, tick);
  hf_fill_rect(ren, (SDL_FRect){r.x + r.w - t, r.y, t, 2}, tick);
  hf_fill_rect(ren, (SDL_FRect){r.x + r.w - 2, r.y, 2, t}, tick);
  hf_fill_rect(ren, (SDL_FRect){r.x, r.y + r.h - 2, t, 2}, tick);
  hf_fill_rect(ren, (SDL_FRect){r.x, r.y + r.h - t, 2, t}, tick);
  hf_fill_rect(ren, (SDL_FRect){r.x + r.w - t, r.y + r.h - 2, t, 2}, tick);
  hf_fill_rect(ren, (SDL_FRect){r.x + r.w - 2, r.y + r.h - t, 2, t}, tick);
}

void hf_bar(SDL_Renderer *ren, SDL_FRect r, float frac, SDL_FColor fill, SDL_FColor frame) {
  if (frac < 0) frac = 0;
  if (frac > 1) frac = 1;
  // A bar always shows a sliver when non-empty, otherwise a nearly-dead ship
  // looks identical to a dead one.
  const float w = (frac > 0.0f && r.w * frac < 1.0f) ? 1.0f : r.w * frac;
  hf_fill_rect(ren, r, (SDL_FColor){0.02f, 0.03f, 0.06f, 0.85f});
  hf_fill_rect(ren, (SDL_FRect){r.x, r.y, w, r.h}, fill);
  hf_rect_outline(ren, r, 1.0f, frame);
}

// ── sprites ──────────────────────────────────────────────────────────────────

hf_sprite *hf_sprite_new(SDL_Renderer *ren, int w, int h) {
  if (w <= 0 || h <= 0) return NULL;
  hf_sprite *s = SDL_calloc(1, sizeof *s);
  if (!s) return NULL;
  s->tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
  if (!s->tex) {
    fprintf(stderr, "hulkfall: sprite %dx%d failed: %s\n", w, h, SDL_GetError());
    SDL_free(s);
    return NULL;
  }
  SDL_SetTextureBlendMode(s->tex, SDL_BLENDMODE_BLEND);
  SDL_SetTextureScaleMode(s->tex, SDL_SCALEMODE_LINEAR);
  s->w = w;
  s->h = h;
  return s;
}

hf_sprite *hf_sprite_from_surface(SDL_Renderer *ren, SDL_Surface *surf) {
  if (!ren || !surf) return NULL;
  hf_sprite *s = SDL_calloc(1, sizeof *s);
  if (!s) return NULL;
  s->tex = SDL_CreateTextureFromSurface(ren, surf);
  if (!s->tex) {
    fprintf(stderr, "hulkfall: sprite from surface failed: %s\n", SDL_GetError());
    SDL_free(s);
    return NULL;
  }
  SDL_SetTextureBlendMode(s->tex, SDL_BLENDMODE_BLEND);
  SDL_SetTextureScaleMode(s->tex, SDL_SCALEMODE_LINEAR);
  s->w = surf->w;
  s->h = surf->h;
  s->src = surf; // borrowed, not owned: see the note on the field
  return s;
}

void hf_sprite_free(hf_sprite *s) {
  if (!s) return;
  if (s->tex) SDL_DestroyTexture(s->tex);
  SDL_free(s);
}

void hf_sprite_begin(SDL_Renderer *ren, hf_sprite *s) {
  SDL_SetRenderTarget(ren, s->tex);
  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(ren, 0, 0, 0, 0);
  SDL_RenderClear(ren);
  // Baking assumes normal alpha blending; additive effects inside a sprite
  // would otherwise accumulate against undefined transparent pixels.
  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
}

void hf_sprite_resume(SDL_Renderer *ren, hf_sprite *s) {
  SDL_SetRenderTarget(ren, s->tex);
  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
}

void hf_sprite_end(SDL_Renderer *ren) {
  SDL_SetRenderTarget(ren, NULL);
  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
}

bool hf_sprite_outline(SDL_Renderer *ren, hf_sprite *s, SDL_FColor color, int thickness) {
  if (!s || !s->tex || thickness < 1) return false;
  if (thickness > 4) thickness = 4;

  SDL_Texture *prev = SDL_GetRenderTarget(ren);
  if (!SDL_SetRenderTarget(ren, s->tex)) return false;
  SDL_Surface *shot = SDL_RenderReadPixels(ren, NULL);
  SDL_SetRenderTarget(ren, prev);
  if (!shot) {
    fprintf(stderr, "hulkfall: outline read failed: %s\n", SDL_GetError());
    return false;
  }

  SDL_Surface *argb = SDL_ConvertSurface(shot, SDL_PIXELFORMAT_ARGB8888);
  SDL_DestroySurface(shot);
  if (!argb) return false;

  const int W = argb->w, H = argb->h, pitch = argb->pitch;
  uint8_t *px = (uint8_t *)argb->pixels;

  uint8_t *solid = calloc((size_t)W * (size_t)H, 1);
  if (!solid) {
    SDL_DestroySurface(argb);
    return false;
  }

  // Anything with meaningful alpha counts as hull. The threshold is low so
  // that the soft anti-aliased rim of a shape still anchors the contour.
  for (int y = 0; y < H; y++) {
    const uint8_t *row = px + (size_t)y * (size_t)pitch;
    for (int x = 0; x < W; x++) {
      if (row[x * 4 + 3] > 8) solid[y * W + x] = 1;
    }
  }

  // Dilate outwards, writing only into empty pixels so the contour sits
  // outside the silhouette instead of eating into it.
  const int or_ = (int)(color.r * 255.0f + 0.5f);
  const int og = (int)(color.g * 255.0f + 0.5f);
  const int ob = (int)(color.b * 255.0f + 0.5f);
  const int oa = (int)(color.a * 255.0f + 0.5f);
  const int t2 = thickness * thickness;

  int painted = 0;
  for (int y = 0; y < H; y++) {
    for (int x = 0; x < W; x++) {
      if (solid[y * W + x]) continue;
      bool near = false;
      for (int dy = -thickness; dy <= thickness && !near; dy++) {
        const int ny = y + dy;
        if (ny < 0 || ny >= H) continue;
        for (int dx = -thickness; dx <= thickness; dx++) {
          const int nx = x + dx;
          if (nx < 0 || nx >= W) continue;
          // Round brush: a square one makes visibly boxy corners on a taper.
          if (dx * dx + dy * dy > t2) continue;
          if (solid[ny * W + nx]) {
            near = true;
            break;
          }
        }
      }
      if (!near) continue;
      uint8_t *p = px + (size_t)y * (size_t)pitch + (size_t)x * 4;
      p[0] = (uint8_t)ob;
      p[1] = (uint8_t)og;
      p[2] = (uint8_t)or_;
      p[3] = (uint8_t)oa;
      painted++;
    }
  }

  const bool ok = SDL_UpdateTexture(s->tex, NULL, px, pitch);
  if (!ok) fprintf(stderr, "hulkfall: outline write failed: %s\n", SDL_GetError());

  free(solid);
  SDL_DestroySurface(argb);
  return ok && painted > 0;
}

void hf_sprite_draw(SDL_Renderer *ren, const hf_sprite *s, float cx, float cy, float rot_deg, float scale,
                    SDL_FColor tint) {
  if (!s || !s->tex) return;
  const float w = (float)s->w * scale;
  const float h = (float)s->h * scale;
  const SDL_FRect dst = {cx - w * 0.5f, cy - h * 0.5f, w, h};
  SDL_SetTextureColorModFloat(s->tex, tint.r, tint.g, tint.b);
  SDL_SetTextureAlphaModFloat(s->tex, tint.a);
  SDL_RenderTextureRotated(ren, s->tex, NULL, &dst, (double)rot_deg, NULL, SDL_FLIP_NONE);
  SDL_SetTextureColorModFloat(s->tex, 1.0f, 1.0f, 1.0f);
  SDL_SetTextureAlphaModFloat(s->tex, 1.0f);
}

// ── post-processing ──────────────────────────────────────────────────────────

bool hf_gfx_post_init(hf_gfx *g) {
  if (g->post_ready) return true;

  g->scene = SDL_CreateTexture(g->ren, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, g->w, g->h);
  if (!g->scene) {
    fprintf(stderr, "hulkfall: no render target (%s); the glow is off\n", SDL_GetError());
    return false;
  }
  SDL_SetTextureScaleMode(g->scene, SDL_SCALEMODE_LINEAR);

  // Two levels: a tight halo and a wide one. One level reads as a smear
  // around bright things; two reads as light in the air.
  const int divs[2] = {4, 10};
  for (int i = 0; i < 2; i++) {
    g->bloom_w[i] = g->w / divs[i] > 1 ? g->w / divs[i] : 1;
    g->bloom_h[i] = g->h / divs[i] > 1 ? g->h / divs[i] : 1;
    g->bloom[i] = SDL_CreateTexture(g->ren, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, g->bloom_w[i],
                                    g->bloom_h[i]);
    if (!g->bloom[i]) return false;
    SDL_SetTextureScaleMode(g->bloom[i], SDL_SCALEMODE_LINEAR);
  }

  // Tunable without a rebuild, because the right amount is a matter of taste
  // and the cost is a matter of hardware. HF_BLOOM=0 turns it off completely.
  g->bloom_amount = 0.0f; // the caller sets it; see --bloom
  g->post_ready = true;
  if (SDL_getenv("HF_POST_DEBUG")) {
    fprintf(stderr, "hulkfall: post ready, scene %dx%d, bloom %dx%d and %dx%d\n", g->w, g->h, g->bloom_w[0],
            g->bloom_h[0], g->bloom_w[1], g->bloom_h[1]);
  }
  return true;
}

void hf_gfx_post_free(hf_gfx *g) {
  if (g->scene) SDL_DestroyTexture(g->scene);
  for (int i = 0; i < 2; i++) {
    if (g->bloom[i]) SDL_DestroyTexture(g->bloom[i]);
    g->bloom[i] = NULL;
  }
  g->scene = NULL;
  g->post_ready = false;
}

void hf_gfx_set_bloom(hf_gfx *g, float amount) { g->bloom_amount = amount; }

void hf_gfx_scene_begin(hf_gfx *g) {
  if (!g->post_ready || g->bloom_amount <= 0.0f) return;
  SDL_SetRenderTarget(g->ren, g->scene);
  // The scene texture has to start opaque black or the downsampled copies
  // would average against uninitialised memory.
  SDL_SetRenderDrawBlendMode(g->ren, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(g->ren, 0, 0, 0, 255);
  SDL_RenderClear(g->ren);
}

void hf_gfx_scene_end(hf_gfx *g) {
  if (!g->post_ready || g->bloom_amount <= 0.0f) return;
  SDL_Renderer *ren = g->ren;
  SDL_SetRenderTarget(ren, NULL);

  // A diagnostic stage: 1 stops after the scene capture, so the cost of the
  // capture and the cost of the composites can be told apart.
  static int stage = -1;
  if (stage < 0) {
    const char *e = SDL_getenv("HF_BLOOM_STAGE");
    stage = (e && e[0]) ? atoi(e) : 2;
  }
  if (stage <= 1) {
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
    SDL_RenderTexture(ren, g->scene, NULL, NULL);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    return;
  }

  // Downsample twice. Each pass averages, and averaging spreads a bright pixel
  // into its neighbours — which is a box blur for the price of a texture copy.
  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
  for (int i = 0; i < 2; i++) {
    SDL_SetRenderTarget(ren, g->bloom[i]);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    SDL_Texture *src = (i == 0) ? g->scene : g->bloom[0];
    SDL_RenderTexture(ren, src, NULL, NULL);
  }

  SDL_SetRenderTarget(ren, NULL);

  // Composite: the world, then the two halos added over it. The small one is
  // drawn twice at a slight offset, which is the cheapest way to soften the
  // square edges a box blur leaves behind.
  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
  SDL_RenderTexture(ren, g->scene, NULL, NULL);

  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_ADD);
  const float a = g->bloom_amount;
  SDL_SetTextureAlphaModFloat(g->bloom[0], a * 0.55f);
  SDL_RenderTexture(ren, g->bloom[0], NULL, NULL);
  SDL_SetTextureAlphaModFloat(g->bloom[1], a * 0.85f);
  SDL_RenderTexture(ren, g->bloom[1], NULL, NULL);
  SDL_SetTextureAlphaModFloat(g->bloom[0], 1.0f);
  SDL_SetTextureAlphaModFloat(g->bloom[1], 1.0f);

  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
}
