// model.c — the C renderer's artwork rebuild, reproduced outside the game so
// the GPU spike has a per-pass oracle.
//
// This is not a second implementation of the damage model: it is damage.c's
// rebuild_artwork() and the four draw helpers it uses, copied line for line and
// driving the same SDL calls (SDL_RenderGeometry / SDL_RenderLine) through the
// same software renderer. Its only job is to answer two questions by
// measurement:
//
//   1. was docs/spike-gpu-damage.md read correctly?  (model output ==
//      wreck_c.png, byte for byte, means yes)
//   2. what does each pass contribute?  (dump the target after each pass and
//      the shader can be checked pass by pass instead of only at the end)
//
// Build:  cc -O2 -o model model.c $(pkg-config --cflags --libs sdl3) -lm
// Run:    ./model <dump-dir-with-hull.argb> <out-dir>
#include <SDL3/SDL.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "spike_data.h"

#define HF_MOD_NONE 255

// gfx.h's tint for an unmodified blit; the hull sprite is drawn through it.
#define HF_WHITE_F ((SDL_FColor){0.925f, 0.941f, 0.973f, 1.0f})

static SDL_Renderer *g_ren;
static SDL_Texture *g_target;
static const char *g_out;

// ── the hash, damage.h's static inline ──────────────────────────────────────
static SDL_FColor hf_rgba(int r, int g, int b, int a) {
  return (SDL_FColor){r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f};
}

// ── gfx.c primitives, copied ────────────────────────────────────────────────
static void hf_line(SDL_Renderer *ren, float x0, float y0, float x1, float y1, SDL_FColor c) {
  SDL_SetRenderDrawColorFloat(ren, c.r, c.g, c.b, c.a);
  SDL_RenderLine(ren, x0, y0, x1, y1);
}

static void hf_fan_at(SDL_Renderer *ren, SDL_FPoint hub, SDL_FColor hub_col, const SDL_FPoint *pts,
                      const SDL_FColor *cols, int n) {
  if (n < 3 || n > 62) return;
  SDL_Vertex v[64];
  int idx[3 * 64];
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

static void hf_fan(SDL_Renderer *ren, const SDL_FPoint *pts, const SDL_FColor *cols, int n, SDL_FColor center) {
  if (n < 3 || n > 62) return;
  float cx = 0, cy = 0;
  for (int i = 0; i < n; i++) {
    cx += pts[i].x;
    cy += pts[i].y;
  }
  hf_fan_at(ren, (SDL_FPoint){cx / (float)n, cy / (float)n}, center, pts, cols, n);
}

// ── the state, from spike.json ──────────────────────────────────────────────
static uint8_t g_mods[SPRITE_H][SPRITE_W]; // module index per pixel, 255 = none
static uint8_t g_hash[N_MODS][64];         // hash.png: 52 slots, 4 to a texel, RGBA

// The baked table, read exactly as the shader will read it. Slot numbers are
// docs/spike-gpu-damage.md section 5's table.
enum {
  H_BORE = 0,   // 11
  H_BITE = 11,  //  9
  H_SPLIT_A = 20, H_SPLIT_B = 21, H_RIB = 22, H_BEND_A = 23, H_BEND_B = 24,
  H_SOOT = 25,  //  9
  H_SOOT2 = 34, //  9
  H_HEAT = 43,  //  9
  H_SCAR = 52,  //  4: the raw hf_mod_hash(seed, idx), little-endian
};
static inline uint8_t HS(int idx, int slot) { return g_hash[idx][slot]; }

// The raw hash, the same uint32_t the C renderer has.
static inline uint32_t scar_hash(int idx) {
  return (uint32_t)HS(idx, H_SCAR) | ((uint32_t)HS(idx, H_SCAR + 1) << 8) |
         ((uint32_t)HS(idx, H_SCAR + 2) << 16) | ((uint32_t)HS(idx, H_SCAR + 3) << 24);
}
static int16_t g_nbr[N_MODS][8];           // sampled from the map, as a shader must

static int module_at_pixel(int x, int y) {
  if (x < 0 || x >= SPRITE_W || y < 0 || y >= SPRITE_H) return -1;
  const uint8_t m = g_mods[y][x];
  return m == HF_MOD_NONE ? -1 : (int)m;
}

static bool pixel_is_living_hull(float x, float y) {
  const int m = module_at_pixel((int)x, (int)y);
  return m >= 0 && ALIVE[m];
}

// ── damage.c, copied ────────────────────────────────────────────────────────
#define HF_VIS_TIER(v) ((int)((v) >> 6))
#define HF_VIS_STEP(v) ((int)(((v) >> 4) & 3))

static void soot_patch(SDL_Renderer *ren, int idx, int slot0, float cx, float cy, float r, float squash,
                       SDL_FColor core, SDL_FColor edge) {
  enum { SEG = 9 };
  SDL_FPoint pts[SEG];
  SDL_FColor cols[SEG];
  for (int i = 0; i < SEG; i++) {
    const float a = 6.2831853f * (float)i / (float)SEG;
    const uint32_t n = HS(idx, slot0 + i);
    const float k = 0.74f + 0.52f * (float)(n % 256u) / 255.0f;
    pts[i] = (SDL_FPoint){cx + cosf(a) * r * k, cy + sinf(a) * r * k * squash};
    cols[i] = edge;
  }
  hf_fan(ren, pts, cols, SEG, core);
}

typedef struct {
  int idx;
  float cx, cy, r;
  SDL_FPoint bite[9], torn[9];
} hf_bite_geo;

static int module_hit_direction(int idx, float *mx, float *my) {
  const uint8_t marks = DMG_MARKS[idx];
  float x = 0.0f, y = 0.0f;
  int marked = 0;
  for (int oct = 0; oct < 8; oct++) {
    if (!(marks & (1u << (unsigned)oct))) continue;
    const float a = -3.14159265f + ((float)oct + 0.5f) * 0.78539816f;
    x += cosf(a);
    y += sinf(a);
    marked++;
  }
  if (marked == 0) {
    // Burn from a hash direction, as damage.c does.
    const float a = (float)(scar_hash(idx) % 628u) * 0.01f;
    x = cosf(a);
    y = sinf(a);
    marked = 1;
  }
  const float len = sqrtf(x * x + y * y);
  if (len > 1e-4f) {
    x /= len;
    y /= len;
  }
  *mx = x;
  *my = y;
  return marked;
}

static void draw_module_scar(SDL_Renderer *ren, int idx, bool metal) {
  const uint8_t vis = DMG_VIS[idx];
  const int tier = HF_VIS_TIER(vis), step = HF_VIS_STEP(vis);
  if (tier <= 0 && step <= 0) return;

  const float c = (float)PX_PER_CELL;
  float mx, my;
  const int marked = module_hit_direction(idx, &mx, &my);
  const float cx = (float)MOD_PX[idx] + c * 0.5f, cy = (float)MOD_PY[idx] + c * 0.5f;
  const float surrounded = (float)marked / 8.0f;

  if (metal) {
    const int a = 88 + 26 * tier + 8 * step + (int)(22.0f * surrounded);
    const float r = c * (0.28f + 0.05f * (float)(tier + step) + 0.05f * surrounded);
    soot_patch(ren, idx, H_SOOT, cx + mx * c * 0.18f, cy + my * c * 0.18f, r, 0.86f,
               hf_rgba(20, 14, 11, a > 165 ? 165 : a), hf_rgba(20, 14, 11, 0));
    soot_patch(ren, idx, H_SOOT2, cx + mx * c * 0.30f, cy + my * c * 0.30f,
               c * (0.19f + 0.05f * (float)step), 0.9f, hf_rgba(10, 7, 6, 96 + 18 * tier),
               hf_rgba(10, 7, 6, 0));
  } else {
    const int a = 118 + 30 * tier + 10 * step;
    const float r = c * (0.28f + 0.06f * (float)(tier + step) + 0.05f * surrounded);
    soot_patch(ren, idx, H_SOOT, cx + mx * c * 0.18f, cy + my * c * 0.18f, r, 0.8f, hf_rgba(84, 10, 20, a),
               hf_rgba(52, 6, 14, 0));
    hf_line(ren, cx + mx * c * 0.34f - 1.4f, cy + my * c * 0.34f - 1.6f, cx + mx * c * 0.05f + 1.2f,
            cy + my * c * 0.05f - 1.8f, hf_rgba(232, 168, 176, 120 + 22 * tier));
#ifndef DROP_SCAR_HASH
    // The raw hash, straight off HF_SPIKE_SLOT_SCAR.
    const uint32_t h = scar_hash(idx);
#else
    // Measuring switch: what the picture costs without that slot.
    const uint32_t h = 0;
#endif
    for (int k = 0; k < 1 + tier / 2; k++) {
#ifndef DROP_SCAR_HASH
      const float ox = ((k == 0) ? -1.6f : 1.5f) + (float)((h >> (k * 5)) % 3u) - 1.0f;
#else
      const float ox = ((k == 0) ? -1.6f : 1.5f) - 1.0f;
#endif
      const float y0 = cy + my * c * 0.22f + 1.0f;
      hf_line(ren, cx + ox, y0, cx + ox + 0.4f, y0 + 1.6f + 0.9f * (float)step, hf_rgba(120, 14, 26, 150));
    }
    if (tier >= 2) {
      hf_line(ren, cx - mx * c * 0.30f - 1.0f, cy - my * c * 0.30f, cx - mx * c * 0.30f + 1.0f,
              cy - my * c * 0.30f + 1.0f, hf_rgba(196, 168, 170, 110));
    }
  }
}

static void bore_geometry(int idx, SDL_FPoint *bore, SDL_FPoint *charred, int seg) {
  const float cx = (float)MOD_PX[idx] + (float)MOD_PW[idx] * 0.5f;
  const float cy = (float)MOD_PY[idx] + (float)MOD_PH[idx] * 0.5f;

  int dead_nbrs = 0, live_nbrs = 0;
  for (int k = 0; k < 8; k++) {
    const uint8_t nb = (uint8_t)g_nbr[idx][k];
    if (nb == HF_MOD_NONE) continue;
    if (ALIVE[nb]) live_nbrs++;
    else dead_nbrs++;
  }
  const int total_nbrs = dead_nbrs + live_nbrs;
  const float openness = total_nbrs > 0 ? (float)dead_nbrs / (float)total_nbrs : 0.0f;

  for (int i = 0; i < seg; i++) {
    const float a = 6.2831853f * (float)i / (float)seg;
    const float ca = cosf(a), sa = sinf(a);
    const uint32_t n = HS(idx, H_BORE + i);
    const float k = 0.90f + 0.22f * (float)(n % 256u) / 255.0f;

    const float circle_r = (float)MOD_PW[idx] * (0.42f + 0.10f * openness) * k;
    const float square_r = (float)MOD_PW[idx] * 0.54f / fmaxf(fabsf(ca), fabsf(sa));
    const float r = circle_r + (square_r - circle_r) * openness;
    const float rc = r + RIM_PX;
    const float rcx = cx + ca * rc, rcy = cy + sa * rc;

    bore[i] = (SDL_FPoint){cx + ca * r, cy + sa * r};
    charred[i] = pixel_is_living_hull(rcx, rcy) ? (SDL_FPoint){rcx, rcy} : bore[i];
  }
}

static bool live_bite(int idx, SDL_FPoint *bite, SDL_FPoint *rim, int seg, float *out_cx, float *out_cy,
                      float *out_r) {
  const uint8_t vis = DMG_VIS[idx];
  const int tier = HF_VIS_TIER(vis), step = HF_VIS_STEP(vis);
  if (tier <= 0) return false;

  const float c = (float)PX_PER_CELL;
  static const float NX[8] = {-0.7071f, 0.0f, 0.7071f, -1.0f, 1.0f, -0.7071f, 0.0f, 0.7071f};
  static const float NY[8] = {-0.7071f, -1.0f, -0.7071f, 0.0f, 0.0f, 0.7071f, 1.0f, 0.7071f};
  float ox = 0.0f, oy = 0.0f;
  int open = 0;
  for (int k = 0; k < 8; k++) {
    if ((uint8_t)g_nbr[idx][k] != HF_MOD_NONE) continue;
    ox += NX[k];
    oy += NY[k];
    open++;
  }

  float push, r;
  if (open > 0) {
    const float l = sqrtf(ox * ox + oy * oy) + 1e-4f;
    ox /= l;
    oy /= l;
    push = c * 0.38f;
    r = c * ((tier >= 3) ? 0.44f : (tier >= 2 ? 0.30f : 0.17f));
  } else {
    if (tier < 2) return false;
    float hx, hy;
    module_hit_direction(idx, &hx, &hy);
    ox = hx;
    oy = hy;
    push = c * 0.15f;
    r = c * ((tier >= 3) ? 0.30f : 0.17f);
  }

  const float cx = (float)MOD_PX[idx] + c * 0.5f + ox * push;
  const float cy = (float)MOD_PY[idx] + c * 0.5f + oy * push;
  const float grow = 0.82f + 0.14f * (float)step;

  for (int i = 0; i < seg; i++) {
    const float a = 6.2831853f * (float)i / (float)seg;
    const uint32_t n = HS(idx, H_BITE + i);
    const float k = (0.76f + 0.48f * (float)(n % 256u) / 255.0f) * grow;
    const float px = cx + cosf(a) * r * k, py = cy + sinf(a) * r * k * 0.94f;
    bite[i] = (SDL_FPoint){px, py};
    const float rx = cx + cosf(a) * (r * k + RIM_PX);
    const float ry = cy + sinf(a) * (r * k * 0.94f + RIM_PX);
    rim[i] = pixel_is_living_hull(rx, ry) ? (SDL_FPoint){rx, ry} : bite[i];
  }

  if (out_cx) *out_cx = cx;
  if (out_cy) *out_cy = cy;
  if (out_r) *out_r = r * grow;
  return true;
}

static void draw_module_splits(SDL_Renderer *ren, int idx, const hf_bite_geo *geo, bool metal) {
  const uint8_t vis = DMG_VIS[idx];
  const int tier = HF_VIS_TIER(vis), step = HF_VIS_STEP(vis);
  if (tier < 1 && step <= 0) return;

  const float c = (float)PX_PER_CELL;
  const float cx = (float)MOD_PX[idx] + c * 0.5f, cy = (float)MOD_PY[idx] + c * 0.5f;
  const bool bitten = geo != NULL;
  const float bx = bitten ? geo->cx : cx;
  const float by = bitten ? geo->cy : cy;
  const float br = bitten ? geo->r : 0.0f;

  if (bitten) {
    const SDL_FColor rib = metal ? hf_rgba(206, 214, 228, 150) : hf_rgba(214, 200, 178, 150);
    const uint32_t n = HS(idx, H_RIB);
    const float a = 6.2831853f * (float)(n % 256u) / 255.0f;
    const float dx = cosf(a), dy = sinf(a);
    for (int k = -1; k <= 1; k++) {
      const float ox = -dy * (float)k * br * 0.42f;
      const float oy = dx * (float)k * br * 0.42f;
      hf_line(ren, bx + ox - dx * br * 0.62f, by + oy - dy * br * 0.62f, bx + ox + dx * br * 0.62f,
              by + oy + dy * br * 0.62f, rib);
    }
  }

  if (tier < 2 && step < 3) return;

  for (int k = 0; k < 2; k++) {
    const uint32_t n = HS(idx, k == 0 ? H_SPLIT_A : H_SPLIT_B);
    const float a = 6.2831853f * (float)(n % 256u) / 255.0f;
    const float dx = cosf(a), dy = sinf(a);
    const float px_ = -dy, py_ = dx;
    const float inner = bitten ? br * 0.7f : c * 0.10f;
    const float outer = c * (0.34f + 0.06f * (float)(tier + step));
    const float bend = ((float)HS(idx, k == 0 ? H_BEND_A : H_BEND_B) / 100.0f - 1.0f) * c * 0.20f;
    const float x0 = bx + dx * inner, y0 = by + dy * inner;
    const float x1 = bx + dx * (inner + outer) * 0.5f + px_ * bend, y1 = by + dy * (inner + outer) * 0.5f + py_ * bend;
    const float x2 = bx + dx * outer, y2 = by + dy * outer;

    if (tier >= 3) {
      const SDL_FColor glow = metal ? hf_rgba(255, 176, 74, 226) : hf_rgba(255, 104, 146, 226);
      hf_line(ren, x0 + px_, y0 + py_, x1 + px_, y1 + py_, hf_rgba(6, 5, 5, 220));
      hf_line(ren, x0 - px_, y0 - py_, x1 - px_, y1 - py_, hf_rgba(6, 5, 5, 220));
      hf_line(ren, x0, y0, x1, y1, glow);
      hf_line(ren, x1, y1, x2, y2, glow);
    } else {
      hf_line(ren, x0, y0, x1, y1, hf_rgba(8, 6, 6, 180));
      hf_line(ren, x1, y1, x2, y2, hf_rgba(8, 6, 6, 180));
    }
  }

  if (bitten) {
    const bool critical = (tier >= 3);
    const SDL_FColor core = metal ? hf_rgba(255, 158, 62, critical ? 196 : 96)
                                  : hf_rgba(255, 88, 132, critical ? 186 : 92);
    const SDL_FColor edge = metal ? hf_rgba(255, 104, 26, 0) : hf_rgba(220, 40, 100, 0);
    soot_patch(ren, idx, H_HEAT, bx, by, br * 0.78f + c * 0.04f, 1.0f, core, edge);
  }
}

// ── the rebuild ─────────────────────────────────────────────────────────────
static void sprite_begin(SDL_Renderer *ren, SDL_Texture *s) {
  SDL_SetRenderTarget(ren, s);
  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(ren, 0, 0, 0, 0);
  SDL_RenderClear(ren);
  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
}

static void sprite_draw(SDL_Renderer *ren, const SDL_Texture *s, float cx, float cy, float rot_deg, float scale,
                        SDL_FColor tint) {
  if (!s) return;
  const float w = (float)SPRITE_W * scale;
  const float h = (float)SPRITE_H * scale;
  const SDL_FRect dst = {cx - w * 0.5f, cy - h * 0.5f, w, h};
  SDL_SetTextureColorModFloat((SDL_Texture *)s, tint.r, tint.g, tint.b);
  SDL_SetTextureAlphaModFloat((SDL_Texture *)s, tint.a);
  SDL_RenderTextureRotated(ren, (SDL_Texture *)s, NULL, &dst, (double)rot_deg, NULL, SDL_FLIP_NONE);
  SDL_SetTextureColorModFloat((SDL_Texture *)s, 1.0f, 1.0f, 1.0f);
  SDL_SetTextureAlphaModFloat((SDL_Texture *)s, 1.0f);
}

static void dump(const char *tag) {
  SDL_Texture *prev = SDL_GetRenderTarget(g_ren);
  SDL_SetRenderTarget(g_ren, g_target);
  SDL_Surface *surf = SDL_RenderReadPixels(g_ren, NULL);
  SDL_SetRenderTarget(g_ren, prev);
  if (!surf) {
    fprintf(stderr, "model: read pixels failed: %s\n", SDL_GetError());
    return;
  }
  SDL_Surface *rgba = SDL_ConvertSurface(surf, SDL_PIXELFORMAT_ABGR8888);
  SDL_DestroySurface(surf);
  char path[1024];
  snprintf(path, sizeof path, "%s/pass-%s.rgba", g_out, tag);
  FILE *f = fopen(path, "wb");
  if (f) {
    fwrite(rgba->pixels, 1, (size_t)rgba->pitch * (size_t)rgba->h, f);
    fclose(f);
  }
  SDL_DestroySurface(rgba);
  printf("model: dumped %s\n", path);
}

static void rebuild(SDL_Renderer *ren, SDL_Texture *hull) {
  enum { SEG = 11, BSEG = 9 };
  SDL_FPoint bore[SEG], charred[SEG];
  const bool metal = (MATERIAL != 1);

  static hf_bite_geo s_bites[N_MODS];
  int n_bites = 0;

  sprite_begin(ren, g_target);
  sprite_draw(ren, hull, (float)SPRITE_W * 0.5f, (float)SPRITE_H * 0.5f, 0.0f, 1.0f, HF_WHITE_F);
  dump("00-hull");

  for (int i = 0; i < N_MODS; i++) {
    if (!ALIVE[i]) continue;
    draw_module_scar(ren, i, metal);
    hf_bite_geo *geo = &s_bites[n_bites];
    if (!live_bite(i, geo->bite, geo->torn, BSEG, &geo->cx, &geo->cy, &geo->r)) continue;
    geo->idx = i;
    n_bites++;
  }
  dump("01-scars");

  for (int i = 0; i < N_MODS; i++) {
    if (ALIVE[i]) continue;
    bore_geometry(i, bore, charred, SEG);
    hf_fan(ren, charred, NULL, SEG, hf_rgba(24, 18, 14, 195));
  }
  for (int b = 0; b < n_bites; b++) {
    hf_fan(ren, s_bites[b].torn, NULL, BSEG, metal ? hf_rgba(24, 18, 14, 200) : hf_rgba(58, 8, 16, 200));
  }
  dump("02-charred");

  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
  for (int i = 0; i < N_MODS; i++) {
    if (ALIVE[i]) continue;
    bore_geometry(i, bore, charred, SEG);
    hf_fan(ren, bore, NULL, SEG, hf_rgba(0, 0, 0, 0));
  }
  for (int b = 0; b < n_bites; b++) hf_fan(ren, s_bites[b].bite, NULL, BSEG, hf_rgba(0, 0, 0, 0));
  dump("03-erased");
  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);

  {
    int b = 0;
    for (int i = 0; i < N_MODS; i++) {
      if (!ALIVE[i]) continue;
      const hf_bite_geo *geo = (b < n_bites && s_bites[b].idx == i) ? &s_bites[b++] : NULL;
      draw_module_splits(ren, i, geo, metal);
    }
  }
  dump("04-splits");
}

int main(int argc, char **argv) {
  if (argc < 3) {
    fprintf(stderr, "usage: model <data-dir> <out-dir>\n");
    return 2;
  }
  const char *data = argv[1];
  g_out = argv[2];

  // The module map, as exported.
  {
    char path[1024];
    snprintf(path, sizeof path, "%s/mods.idx", data);
    FILE *f = fopen(path, "rb");
    if (!f || fread(g_mods, 1, sizeof g_mods, f) != sizeof g_mods) {
      fprintf(stderr, "model: cannot read %s\n", path);
      return 2;
    }
    fclose(f);
    // The map stores index + 1, so 0 can mean "no module".
    for (int y = 0; y < SPRITE_H; y++) {
      for (int x = 0; x < SPRITE_W; x++) {
        const uint8_t v = g_mods[y][x];
        g_mods[y][x] = (v == 0) ? (uint8_t)HF_MOD_NONE : (uint8_t)(v - 1);
      }
    }
  }

  {
    char path[1024];
    snprintf(path, sizeof path, "%s/hash.rgba", data);
    FILE *f = fopen(path, "rb");
    if (!f || fread(g_hash, 1, sizeof g_hash, f) != sizeof g_hash) {
      fprintf(stderr, "model: cannot read %s\n", path);
      return 2;
    }
    fclose(f);
  }

  // Neighbours by sampling the map at the eight cell offsets — the same rule
  // the shader has to use, so a disagreement with spike.json's table shows up
  // here rather than in the shader.
  for (int i = 0; i < N_MODS; i++) {
    for (int k = 0; k < 8; k++) {
      static const int DX[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
      static const int DY[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
      const int gx = MOD_GX[i] + DX[k], gy = MOD_GY[i] + DY[k];
      int m = -1;
      if (gx >= 0 && gy >= 0 && gy < SPRITE_H && gx < SPRITE_W) {
        const int px = MARGIN + gx * PX_PER_CELL, py = MARGIN + gy * PX_PER_CELL;
        if (px >= 0 && px < SPRITE_W && py >= 0 && py < SPRITE_H) {
          const uint8_t v = g_mods[py][px];
          if (v != HF_MOD_NONE && (MOD_GX[v] != gx || MOD_GY[v] != gy)) {
            fprintf(stderr, "model: cell (%d,%d) holds module %d whose grid is (%d,%d)\n", gx, gy, v,
                    MOD_GX[v], MOD_GY[v]);
          }
          m = (v == HF_MOD_NONE) ? -1 : (int)v;
        }
      }
      g_nbr[i][k] = (int16_t)m;
      if (m != MOD_NBR[i][k]) {
        fprintf(stderr, "model: nbr mismatch mod %d k %d: sampled %d, spike.json %d\n", i, k, m, MOD_NBR[i][k]);
      }
    }
  }

  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  SDL_setenv_unsafe("SDL_VIDEODRIVER", "dummy", 1);
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    fprintf(stderr, "model: SDL_Init failed: %s\n", SDL_GetError());
    return 1;
  }
  SDL_Window *win = SDL_CreateWindow("spike-model", 320, 240, SDL_WINDOW_HIDDEN);
  if (!win) {
    fprintf(stderr, "model: window failed: %s\n", SDL_GetError());
    return 1;
  }
  g_ren = SDL_CreateRenderer(win, NULL);
  if (!g_ren) {
    fprintf(stderr, "model: renderer failed: %s\n", SDL_GetError());
    return 1;
  }
  printf("model: video=%s render=%s\n", SDL_GetCurrentVideoDriver(), SDL_GetRendererName(g_ren));
  SDL_SetRenderDrawBlendMode(g_ren, SDL_BLENDMODE_BLEND);

  // The hull sprite, exactly as hf_sprite_from_surface makes it.
  {
    char path[1024];
    snprintf(path, sizeof path, "%s/hull.argb", data);
    FILE *f = fopen(path, "rb");
    static uint8_t pixels[SPRITE_W * SPRITE_H * 4];
    if (!f || fread(pixels, 1, sizeof pixels, f) != sizeof pixels) {
      fprintf(stderr, "model: cannot read %s\n", path);
      return 2;
    }
    fclose(f);
    SDL_Surface *surf = SDL_CreateSurfaceFrom(SPRITE_W, SPRITE_H, SDL_PIXELFORMAT_ARGB8888, pixels,
                                              SPRITE_W * 4);
    SDL_Texture *hull = SDL_CreateTextureFromSurface(g_ren, surf);
    SDL_SetTextureBlendMode(hull, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(hull, SDL_SCALEMODE_LINEAR);

    g_target = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, SPRITE_W,
                                 SPRITE_H);
    SDL_SetTextureBlendMode(g_target, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(g_target, SDL_SCALEMODE_LINEAR);
    if (!hull || !g_target) {
      fprintf(stderr, "model: textures failed: %s\n", SDL_GetError());
      return 1;
    }
    rebuild(g_ren, hull);
    SDL_SetRenderTarget(g_ren, NULL);
  }

  SDL_Quit();
  return 0;
}
