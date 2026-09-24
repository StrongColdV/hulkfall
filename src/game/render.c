// render.c — the look of the game.
//
// Three ideas carry the StarSector resemblance, and all three are procedural:
//
//   1. Hulls are generated, not drawn. A single half-width curve along the
//      length gives the silhouette, and a fan lit from the top-left gives the
//      smooth painted shading (see ship.c for the first half of that).
//   2. A hull never changes once built, so it bakes into its own texture and
//      is blitted at any angle. This is also the hook the destruction model
//      needs: damage will edit baked pixels rather than re-tessellate.
//   3. Depth comes from additive light — nebulae, star layers and engine
//      flames are all the same soft radial blob at different scales.
#include "render.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "game/ship.h"
#include "game/waves.h"

// ── deterministic helpers ────────────────────────────────────────────────────

static float wrapf(float v, float m) {
  v = fmodf(v, m);
  return v < 0.0f ? v + m : v;
}

// Rotates a point in a ship's local frame (nose at -Y) into screen space.
// Positive degrees turn clockwise on screen, matching SDL_RenderTextureRotated.
static void rot_pt(float lx, float ly, float deg, float *ox, float *oy) {
  const float a = deg * 0.017453292f;
  const float c = cosf(a), s = sinf(a);
  *ox = lx * c - ly * s;
  *oy = lx * s + ly * c;
}

// ── starfield and sky ────────────────────────────────────────────────────────

// Defined with the ship drawing below; the planet's limb needs it.
static void ring_outline(SDL_Renderer *ren, float cx, float cy, float r, int seg, SDL_FColor c, float thick);

#define HF_STAR_COUNT 620
#define HF_STAR_LAYERS 5
#define HF_SKY_PUFFS 78
#define HF_SKY_FLARES 9
#define HF_SKY_DUST 16

typedef struct {
  float x, y;
  uint8_t layer;
  float bright;
  float phase;  // twinkle offset
  uint8_t rgb[3];
} hf_star;

typedef struct {
  float x, y, r;
  uint8_t rgb[3];
  float a;
} hf_puff;

static struct {
  hf_star stars[HF_STAR_COUNT];
  hf_puff puffs[HF_SKY_PUFFS];
  hf_puff dust[HF_SKY_DUST];
  uint16_t flares[HF_SKY_FLARES];
  int n_flares;
  // A distant galaxy: centre, radii, angle.
  float gal_x, gal_y, gal_a, gal_b, gal_rot;
  uint64_t seed;
  int w, h;
  bool ready;
} s_sky;

static void ensure_sky(uint64_t seed, int w, int h) {
  if (s_sky.ready && s_sky.seed == seed && s_sky.w == w && s_sky.h == h) return;

  // A dedicated stream, so adding a star never shifts anything else.
  hf_rng r;
  hf_rng_seed(&r, seed ^ 0x9e3779b97f4a7c15ULL, 0x5c);

  // ── stars ──
  //
  // Real starfields are not white dots on black. They run from blue-white
  // through amber to dull red, they are not evenly distributed, and the
  // brightest few have diffraction spikes. All three of those are cheap and
  // all three are most of what makes a sky look photographed rather than
  // filled in.
  static const struct {
    int rgb[3];
    float weight;
  } TINT[] = {
      {{168, 196, 255}, 0.34f}, // hot blue-white
      {{214, 224, 255}, 0.30f}, // white
      {{255, 244, 214}, 0.20f}, // warm white
      {{255, 208, 150}, 0.11f}, // amber
      {{255, 168, 140}, 0.05f}, // red dwarf
  };

  for (int i = 0; i < HF_STAR_COUNT; i++) {
    hf_star *st = &s_sky.stars[i];
    st->x = hf_rng_range(&r, 0.0f, (float)w);
    st->y = hf_rng_range(&r, 0.0f, (float)h);
    // Far more faint stars than bright ones, which is the whole of the
    // apparent depth.
    const float roll = hf_rng_f(&r);
    st->layer = (uint8_t)(roll < 0.45f ? 0 : (roll < 0.72f ? 1 : (roll < 0.88f ? 2 : (roll < 0.97f ? 3 : 4))));
    st->bright = hf_rng_range(&r, 0.25f, 1.0f);
    st->phase = hf_rng_range(&r, 0.0f, 6.2831853f);

    float pick = hf_rng_f(&r), acc = 0.0f;
    int t = 0;
    for (int k = 0; k < 5; k++) {
      acc += TINT[k].weight;
      if (pick <= acc) {
        t = k;
        break;
      }
    }
    st->rgb[0] = (uint8_t)TINT[t].rgb[0];
    st->rgb[1] = (uint8_t)TINT[t].rgb[1];
    st->rgb[2] = (uint8_t)TINT[t].rgb[2];
  }

  // The brightest handful get spikes. Four crossing lines is the cheapest
  // thing that reads as a telescope rather than a dot.
  s_sky.n_flares = 0;
  for (int i = 0; i < HF_STAR_COUNT && s_sky.n_flares < HF_SKY_FLARES; i++) {
    if (s_sky.stars[i].layer == 4) s_sky.flares[s_sky.n_flares++] = (uint16_t)i;
  }

  // ── nebulae ──
  //
  // Built from many small puffs grouped into clusters rather than a few huge
  // ones. Four enormous blobs read as four enormous blobs; a hundred and fifty
  // puffs read as cloud, because the eye finds the filaments between them.
  static const struct {
    float fx, fy, spread;
    int rgb[3];
  } CLUSTER[] = {
      {0.18f, 0.20f, 0.20f, {72, 44, 150}},  // violet
      {0.80f, 0.34f, 0.17f, {24, 96, 140}},  // teal
      {0.46f, 0.80f, 0.22f, {140, 40, 96}},  // magenta
      {0.92f, 0.88f, 0.15f, {30, 70, 120}},  // deep blue
      {0.34f, 0.52f, 0.13f, {150, 90, 40}},  // rust
  };
  const int NC = (int)(sizeof CLUSTER / sizeof CLUSTER[0]);

  for (int i = 0; i < HF_SKY_PUFFS; i++) {
    const int c = hf_rng_int(&r, 0, NC - 1);
    hf_puff *pf = &s_sky.puffs[i];
    // Two gaussian-ish offsets by averaging: cheaper than a real gaussian and
    // indistinguishable at this scale.
    const float gx = (hf_rng_f(&r) + hf_rng_f(&r) + hf_rng_f(&r)) / 1.5f - 1.0f;
    const float gy = (hf_rng_f(&r) + hf_rng_f(&r) + hf_rng_f(&r)) / 1.5f - 1.0f;
    pf->x = (CLUSTER[c].fx + gx * CLUSTER[c].spread) * (float)w;
    pf->y = (CLUSTER[c].fy + gy * CLUSTER[c].spread) * (float)h;
    pf->r = hf_rng_range(&r, 0.05f, 0.19f) * (float)h;
    const float v = hf_rng_range(&r, 0.65f, 1.35f);
    pf->rgb[0] = (uint8_t)fminf(255.0f, (float)CLUSTER[c].rgb[0] * v);
    pf->rgb[1] = (uint8_t)fminf(255.0f, (float)CLUSTER[c].rgb[1] * v);
    pf->rgb[2] = (uint8_t)fminf(255.0f, (float)CLUSTER[c].rgb[2] * v);
    pf->a = hf_rng_range(&r, 0.05f, 0.16f);
  }

  // Dust lanes: dark blobs over the nebulae. Light with nothing in front of it
  // looks like a gradient; light with something dark in front of it looks like
  // distance.
  for (int i = 0; i < HF_SKY_DUST; i++) {
    hf_puff *pf = &s_sky.dust[i];
    pf->x = hf_rng_range(&r, 0.0f, 1.0f) * (float)w;
    pf->y = hf_rng_range(&r, 0.0f, 1.0f) * (float)h;
    pf->r = hf_rng_range(&r, 0.04f, 0.13f) * (float)h;
    pf->a = hf_rng_range(&r, 0.25f, 0.55f);
  }

  // ── a distant galaxy ──
  s_sky.gal_x = hf_rng_range(&r, 0.15f, 0.85f) * (float)w;
  s_sky.gal_y = hf_rng_range(&r, 0.10f, 0.90f) * (float)h;
  s_sky.gal_a = hf_rng_range(&r, 0.055f, 0.085f) * (float)h;
  s_sky.gal_b = s_sky.gal_a * hf_rng_range(&r, 0.22f, 0.34f);
  s_sky.gal_rot = hf_rng_range(&r, 0.0f, 3.14159265f);

  s_sky.seed = seed;
  s_sky.w = w;
  s_sky.h = h;
  s_sky.ready = true;
}

// A rotated ellipse, for the galaxy.
static void gal_ellipse(SDL_Renderer *ren, float cx, float cy, float a, float b, float rot, SDL_FColor c) {
  enum { SEG = 24 };
  SDL_FPoint pts[SEG];
  SDL_FColor cols[SEG];
  const float cr = cosf(rot), sr = sinf(rot);
  for (int i = 0; i < SEG; i++) {
    const float t = 6.2831853f * (float)i / (float)SEG;
    const float ex = cosf(t) * a, ey = sinf(t) * b;
    pts[i].x = cx + ex * cr - ey * sr;
    pts[i].y = cy + ex * sr + ey * cr;
    // Brighter at the two ends, which is what makes it a galaxy and not a
    // smear: the core of a tilted disc is what you see.
    const float k = 0.45f + 0.55f * fabsf(cosf(t));
    cols[i] = hf_rgba(c.r * 255.0f, c.g * 255.0f, c.b * 255.0f, c.a * k);
  }
  hf_fan(ren, pts, cols, SEG, hf_rgba(0, 0, 0, 0));
}

// One frame of sky.
//
// `t` drives the twinkle and nothing else, and it comes from the run clock
// rather than from the wall: a headless screenshot at --sim 300 has to be the
// same image every time.
static void render_sky(hf_gfx *g, float cam_x, float cam_y, uint64_t seed, float t) {
  SDL_Renderer *ren = g->ren;
  const int W = g->w, H = g->h;

  hf_blend(ren, SDL_BLENDMODE_NONE);
  hf_grad_rect(ren, (SDL_FRect){0, 0, (float)W, (float)H}, hf_rgb(11, 14, 26), hf_rgb(7, 9, 18), hf_rgb(4, 5, 11),
              hf_rgb(8, 10, 20));
  hf_blend(ren, SDL_BLENDMODE_BLEND);

  ensure_sky(seed, W, H);

  const float pw = (float)W, ph = (float)H;

  // ── nebulae, furthest first ──
  hf_blend(ren, SDL_BLENDMODE_ADD);
  for (int i = 0; i < HF_SKY_PUFFS; i++) {
    const hf_puff *pf = &s_sky.puffs[i];
    const float px = wrapf(pf->x - cam_x * 0.010f, pw * 1.6f) - pw * 0.3f;
    const float py = wrapf(pf->y - cam_y * 0.010f, ph * 1.6f) - ph * 0.3f;
    // Off-screen puffs are the majority at any moment; skipping them is most
    // of the reason a hundred and fifty is affordable.
    if (px < -pf->r || py < -pf->r || px > pw + pf->r || py > ph + pf->r) continue;
    // Slightly larger and softer than the count suggests, so halving the
    // number of puffs does not thin the cloud out — the structure comes from
    // where they are, not from how many.
    hf_blob(ren, px, py, pf->r * 1.35f, hf_rgba(pf->rgb[0], pf->rgb[1], pf->rgb[2], (int)(pf->a * 255.0f)),
            hf_rgba(0, 0, 0, 0), 8);
  }

  // ── the galaxy ──
  {
    const float gx = wrapf(s_sky.gal_x - cam_x * 0.006f, pw * 1.4f) - pw * 0.2f;
    const float gy = wrapf(s_sky.gal_y - cam_y * 0.006f, ph * 1.4f) - ph * 0.2f;
    gal_ellipse(ren, gx, gy, s_sky.gal_a * 1.8f, s_sky.gal_b * 1.8f, s_sky.gal_rot,
                hf_rgba(150, 160, 220, 0.10f));
    gal_ellipse(ren, gx, gy, s_sky.gal_a, s_sky.gal_b, s_sky.gal_rot, hf_rgba(210, 214, 255, 0.30f));
    hf_blob(ren, gx, gy, s_sky.gal_b * 1.5f, hf_rgba(255, 246, 230, 0.55f), hf_rgba(0, 0, 0, 0), 10);
  }

  // ── dust, over the light ──
  hf_blend(ren, SDL_BLENDMODE_BLEND);
  for (int i = 0; i < HF_SKY_DUST; i++) {
    const hf_puff *pf = &s_sky.dust[i];
    const float px = wrapf(pf->x - cam_x * 0.014f, pw * 1.5f) - pw * 0.25f;
    const float py = wrapf(pf->y - cam_y * 0.014f, ph * 1.5f) - ph * 0.25f;
    if (px < -pf->r || py < -pf->r || px > pw + pf->r || py > ph + pf->r) continue;
    hf_blob(ren, px, py, pf->r * 1.2f, hf_rgba(3, 4, 9, (int)(pf->a * 255.0f)), hf_rgba(3, 4, 9, 0), 7);
  }

  // ── stars ──
  hf_blend(ren, SDL_BLENDMODE_BLEND);
  static const float PARALLAX[HF_STAR_LAYERS] = {0.018f, 0.040f, 0.075f, 0.130f, 0.210f};
  for (int i = 0; i < HF_STAR_COUNT; i++) {
    const hf_star *st = &s_sky.stars[i];
    const float p = PARALLAX[st->layer];
    const float sx = wrapf(st->x - cam_x * p, pw);
    const float sy = wrapf(st->y - cam_y * p, ph);
    const float size = st->layer >= 4 ? 2.0f : (st->layer == 3 ? 2.0f : 1.0f);
    const float base = st->layer >= 4 ? 1.0f : (0.28f + 0.16f * (float)st->layer);
    // Twinkle: a slow, shallow modulation. Deep twinkling on every star looks
    // like static; on the bright ones it looks like atmosphere.
    const float tw = 1.0f - 0.22f * (0.5f + 0.5f * sinf(t * 1.7f + st->phase)) * (st->layer >= 3 ? 1.0f : 0.35f);
    const int a = (int)(st->bright * base * tw * 255.0f);
    if (a < 4) continue;
    hf_fill_rect(ren, (SDL_FRect){sx, sy, size, size}, hf_rgba(st->rgb[0], st->rgb[1], st->rgb[2], a));
  }

  // ── the bright ones, with spikes ──
  hf_blend(ren, SDL_BLENDMODE_ADD);
  for (int i = 0; i < s_sky.n_flares; i++) {
    const hf_star *st = &s_sky.stars[s_sky.flares[i]];
    const float sx = wrapf(st->x - cam_x * PARALLAX[st->layer], pw);
    const float sy = wrapf(st->y - cam_y * PARALLAX[st->layer], ph);
    const float tw = 0.75f + 0.25f * sinf(t * 1.3f + st->phase);
    hf_blob(ren, sx, sy, 7.0f, hf_rgba(st->rgb[0], st->rgb[1], st->rgb[2], (int)(90.0f * tw)),
            hf_rgba(0, 0, 0, 0), 10);
    const float L = 13.0f * tw;
    const SDL_FColor c = hf_rgba(st->rgb[0], st->rgb[1], st->rgb[2], (int)(120.0f * tw));
    hf_line(ren, sx - L, sy, sx + L, sy, c);
    hf_line(ren, sx, sy - L, sx, sy + L, c);
    // Two diagonals, shorter: a four-point star reads as a lens, an eight-point
    // one reads as a decoration.
    const float D = L * 0.42f;
    hf_line(ren, sx - D, sy - D, sx + D, sy + D, hf_with_alpha(c, c.a / 255.0f * 0.5f));
    hf_line(ren, sx - D, sy + D, sx + D, sy - D, hf_with_alpha(c, c.a / 255.0f * 0.5f));
  }

  // ── the planet ──
  {
    const float cx = pw * 0.87f - cam_x * 0.006f;
    const float cy = ph * 0.16f - cam_y * 0.006f;
    const float r = ph * 0.26f;
    const int seg = 34;
    SDL_FPoint pts[34];
    SDL_FColor cols[34];
    for (int i = 0; i < seg; i++) {
      const float a = 6.2831853f * (float)i / (float)seg;
      const float px = cosf(a), py = sinf(a);
      pts[i].x = cx + px * r;
      pts[i].y = cy + py * r;
      const float d = px * -0.55f + py * -0.83f;
      const float k = 0.14f + 0.34f * (d * 0.5f + 0.5f);
      cols[i] = hf_rgb((int)(76 * k + 12), (int)(84 * k + 15), (int)(116 * k + 26));
    }
    hf_blend(ren, SDL_BLENDMODE_BLEND);
    hf_fan(ren, pts, cols, seg, hf_rgb(40, 46, 70));

    // The lit limb, then the atmosphere spilling past it.
    hf_blend(ren, SDL_BLENDMODE_ADD);
    ring_outline(ren, cx, cy, r * 0.995f, 34, hf_rgba(120, 170, 240, 34), 1.5f);
    hf_blob(ren, cx, cy, r * 1.035f, hf_rgba(46, 84, 140, 30), hf_rgba(0, 0, 0, 0), 26);
    // A crescent of sunlight on the far limb, so the planet has a direction.
    ring_outline(ren, cx - r * 0.30f, cy - r * 0.44f, r * 0.72f, 20, hf_rgba(180, 210, 255, 16), 2.0f);
  }

  hf_blend(ren, SDL_BLENDMODE_BLEND);
}

// A world-to-screen transform. The sandbox needs one because it zooms: at the
// fleet-wide scale every hull is sixty pixels long and the damage — the entire
// point of the mode — is invisible.
typedef struct {
  float cam_x, cam_y;
  float zoom;
  float ox, oy; // screen position the camera centre lands on
  float shake_x, shake_y;
} hf_view;

static void view_project(const hf_view *v, float wx, float wy, float *sx, float *sy) {
  *sx = v->ox + (wx - v->cam_x) * v->zoom + v->shake_x;
  *sy = v->oy + (wy - v->cam_y) * v->zoom + v->shake_y;
}

// ── ships ────────────────────────────────────────────────────────────────────

// Draws a generated hull and the flames coming out of its engine modules.
// `world_scale` is screen pixels per world unit, so the same call works for a
// fighter and a capital.
static void draw_design(hf_gfx *g, const hf_ship_design *d, float cx, float cy, float rot, float world_scale,
                        float thrust) {
  SDL_Renderer *ren = g->ren;
  const float spr_scale = world_scale * d->world_per_px;

  float ax, ay;
  rot_pt(0.0f, 1.0f, rot, &ax, &ay);

  hf_blend(ren, SDL_BLENDMODE_ADD);
  for (int n = 0; n < d->n_mods; n++) {
    const hf_module *m = &d->mods[n];
    if (m->kind != HF_CELL_ENGINE) continue;

    // The nozzle mouth is the aft edge of the engine module.
    float ox, oy;
    rot_pt(m->wx, m->wy + d->cell * 0.5f, rot, &ox, &oy);
    const float ex = cx + ox * world_scale, ey = cy + oy * world_scale;

    const float len = d->cell * (2.4f + 1.6f * thrust) * world_scale;
    const float wid = d->cell * 0.44f * world_scale * (0.75f + 0.35f * thrust);
    hf_plume(ren, ex, ey, ax, ay, len, wid, hf_rgba(255, 138, 40, 165), 14);
    hf_plume(ren, ex, ey, ax, ay, len * 0.52f, wid * 0.62f, hf_rgba(255, 226, 168, 205), 12);
    hf_blob(ren, ex, ey, d->cell * 0.42f * world_scale, hf_rgba(255, 244, 214, 235), hf_rgba(255, 160, 60, 0), 10);
  }
  hf_blend(ren, SDL_BLENDMODE_BLEND);

  hf_sprite_draw(ren, d->sprite, cx, cy, rot, spr_scale, HF_WHITE_F);
}

// The parade the framework shows before there is a war to fight: one hull per
// faction, plus a size ladder. Milestone 3 replaces this with real entities.
#define HF_FLEET_MAX 10

static struct {
  hf_ship_design designs[HF_FLEET_MAX];
  int n;
  uint64_t seed;
  bool ready;
} s_fleet;

static void free_fleet(void) {
  for (int i = 0; i < s_fleet.n; i++) hf_ship_design_free(&s_fleet.designs[i]);
  s_fleet.n = 0;
  s_fleet.ready = false;
}

static void ensure_fleet(SDL_Renderer *ren, uint64_t seed) {
  if (s_fleet.ready && s_fleet.seed == seed) return;
  free_fleet();

  hf_rng rng;
  hf_rng_seed(&rng, seed, 0xfa11);
  for (int f = 0; f < HF_FACTION_COUNT; f++) {
    if (s_fleet.n >= HF_FLEET_MAX) break;
    const hf_size_class sz = (f == HF_FACTION_REMNANT) ? HF_SIZE_CRUISER : HF_SIZE_FRIGATE;
    if (hf_ship_generate(&s_fleet.designs[s_fleet.n], ren, &rng, (hf_faction)f, sz)) s_fleet.n++;
  }
  s_fleet.seed = seed;
  s_fleet.ready = true;
}

// ── HUD ──────────────────────────────────────────────────────────────────────

static float s_fps = 0.0f;
static char s_label[80] = "";

void hf_render_set_fps(float fps) { s_fps = fps; }
void hf_render_set_label(const char *label) {
  snprintf(s_label, sizeof s_label, "%s", label ? label : "");
}

// One labelled bar row: caption left, bar right, value right-aligned.
static void stat_row(hf_gfx *g, float x, float y, float w, const char *cap, const char *val, float frac,
                     SDL_FColor color) {
  hf_font *f = g->font;
  hf_blend(g->ren, SDL_BLENDMODE_BLEND);
  hf_text(g->ren, f, x, y, cap, HF_AMBER_F);
  const float bx = x + 34.0f;
  const float bw = w - 34.0f - 34.0f;
  hf_bar(g->ren, (SDL_FRect){bx, y - 1, bw, 9}, frac, color, hf_with_alpha(color, 0.65f));
  hf_text_right(g->ren, f, x + w, y, val, hf_shade(color, 1.15f));
}

static void render_hud(hf_gfx *g, const hf_world *w) {
  SDL_Renderer *ren = g->ren;
  const int W = g->w, H = g->h;
  const hf_player *p = &w->player;
  char buf[128];

  // ── top-left: identity and run state
  {
    const SDL_FRect r = {16, 16, 296, 76};
    hf_panel(ren, r, hf_rgba(6, 9, 18, 205), HF_AMBER_DIM_F);
    hf_text(ren, g->font_big, r.x + 10, r.y + 8, "HULKFALL", HF_AMBER_F);

    snprintf(buf, sizeof buf, "SEED %llu", (unsigned long long)w->seed);
    hf_text(ren, g->font, r.x + 10, r.y + 30, buf, hf_with_alpha(HF_WHITE_F, 0.72f));

    const int mins = (int)(w->time / 60.0f);
    const float secs = w->time - (float)mins * 60.0f;
    snprintf(buf, sizeof buf, "T %02d:%04.1f", mins, secs);
    hf_text(ren, g->font, r.x + 10, r.y + 42, buf, hf_with_alpha(HF_WHITE_F, 0.72f));

    snprintf(buf, sizeof buf, "TICK %llu", (unsigned long long)w->tick);
    hf_text_right(ren, g->font, r.x + r.w - 10, r.y + 30, buf, hf_with_alpha(HF_WHITE_F, 0.72f));

    hf_text_right(ren, g->font, r.x + r.w - 10, r.y + 42, "M1 HULLS", HF_AMBER_DIM_F);
    hf_text(ren, g->font, r.x + 10, r.y + 58, s_label, hf_with_alpha(HF_CYAN_F, 0.85f));
  }

  // ── top-right: performance
  {
    const SDL_FRect r = {(float)W - 176, 16, 160, 40};
    hf_panel(ren, r, hf_rgba(6, 9, 18, 205), HF_AMBER_DIM_F);
    if (s_fps > 0.0f) {
      snprintf(buf, sizeof buf, "FPS %5.1f", s_fps);
    } else {
      snprintf(buf, sizeof buf, "FPS  ----");
    }
    hf_text_right(ren, g->font, r.x + r.w - 10, r.y + 9, buf, HF_AMBER_F);
    hf_text(ren, g->font, r.x + 10, r.y + 9, "SIM", hf_with_alpha(HF_WHITE_F, 0.6f));
    hf_text(ren, g->font, r.x + 10, r.y + 21, "60HZ FIXED", hf_with_alpha(HF_WHITE_F, 0.45f));
  }

  // ── bottom-left: the durability stack
  {
    const SDL_FRect r = {16, (float)H - 132, 320, 116};
    hf_panel(ren, r, hf_rgba(6, 9, 18, 210), HF_AMBER_DIM_F);

    const float x = r.x + 12, wdt = r.w - 24;

    snprintf(buf, sizeof buf, "%3.0f", p->shield);
    stat_row(g, x, r.y + 12, wdt, "SHD", buf, p->shield / p->shield_max, HF_CYAN_F);

    snprintf(buf, sizeof buf, "%3.0f", p->armor);
    stat_row(g, x, r.y + 28, wdt, "ARM", buf, p->armor / p->armor_max, HF_AMBER_F);

    snprintf(buf, sizeof buf, "%3.0f", p->hull);
    stat_row(g, x, r.y + 44, wdt, "HUL", buf, p->hull / p->hull_max, HF_GREEN_F);

    snprintf(buf, sizeof buf, "%3.0f%%", p->flux * 100.0f);
    stat_row(g, x, r.y + 60, wdt, "FLX", buf, p->flux, HF_RED_F);

    // Level and the run's progress towards the next one.
    snprintf(buf, sizeof buf, "LV %d", p->level);
    hf_text(ren, g->font, x, r.y + 80, buf, HF_AMBER_F);
    const float bx = x + 42.0f, bw = wdt - 42.0f;
    hf_bar(ren, (SDL_FRect){bx, r.y + 79, bw, 9}, p->xp / p->xp_next, hf_rgb(150, 210, 255),
           hf_rgba(90, 140, 190, 190));
    snprintf(buf, sizeof buf, "%2.0f/%2.0f", p->xp, p->xp_next);
    hf_text_right(ren, g->font, x + wdt, r.y + 92, buf, hf_with_alpha(HF_WHITE_F, 0.6f));
    hf_text(ren, g->font, x, r.y + 92, "SALVAGE", hf_with_alpha(HF_WHITE_F, 0.45f));
  }

  // ── bottom-centre: controls reminder, which doubles as a status line
  {
    hf_text_center(ren, g->font, (float)W * 0.5f, (float)H - 30,
                   "WASD THRUST    MOUSE AIM    WEAPONS AUTO-FIRE    ESC QUIT", hf_with_alpha(HF_AMBER_F, 0.5f));
  }

  // ── centre reticle: four ticks and a dot, no crosshair clutter
  {
    const float cx = (float)W * 0.5f, cy = (float)H * 0.5f;
    const SDL_FColor c = hf_with_alpha(HF_AMBER_F, 0.40f);
    hf_fill_rect(ren, (SDL_FRect){cx - 9, cy - 0.5f, 5, 1}, c);
    hf_fill_rect(ren, (SDL_FRect){cx + 4, cy - 0.5f, 5, 1}, c);
    hf_fill_rect(ren, (SDL_FRect){cx - 0.5f, cy - 9, 1, 5}, c);
    hf_fill_rect(ren, (SDL_FRect){cx - 0.5f, cy + 4, 1, 5}, c);
  }

  // ── frame vignette: darkens the corners so the HUD plates sit in shadow
  {
    hf_blend(ren, SDL_BLENDMODE_BLEND);
    const float d = 90.0f;
    const SDL_FColor e = hf_rgba(0, 0, 0, 110), t = hf_rgba(0, 0, 0, 0);
    hf_grad_rect(ren, (SDL_FRect){0, 0, (float)W, d}, e, e, t, t);
    hf_grad_rect(ren, (SDL_FRect){0, (float)H - d, (float)W, d}, t, t, e, e);
  }
}

// ── frames ───────────────────────────────────────────────────────────────────

void hf_render_reset(void) {
  s_sky.ready = false;
  free_fleet();
}

void hf_render_frame(hf_gfx *g, const hf_world *w) {
  hf_gfx_begin(g, hf_rgb(5, 6, 12));
  render_sky(g, w->cam_x, w->cam_y, w->seed, w->time);
  ensure_fleet(g->ren, w->seed);

  // A loose parade: the hero amidships, the rest of the roster around it.
  const float cx = (float)g->w * 0.5f;
  const float cy = (float)g->h * 0.5f;
  static const struct {
    float dx, dy, rot, ws;
  } SLOTS[HF_FLEET_MAX] = {
      {0, 0, 0, 1.0f},        {-330, 150, -26, 0.85f}, {350, -140, 152, 0.8f}, {-260, -190, 34, 0.7f},
      {300, 180, -168, 0.75f}, {-430, 20, 88, 0.62f},  {150, 250, -70, 0.55f}, {430, 60, 120, 0.6f},
      {-120, -270, 12, 0.5f}, {60, -300, -150, 0.5f},
  };

  for (int i = 0; i < s_fleet.n; i++) {
    const float thrust = 0.55f + 0.22f * sinf(w->time * 4.3f + (float)i * 1.7f);
    const float rot = SLOTS[i].rot + w->ship.rot * 14.0f;
    draw_design(g, &s_fleet.designs[i], cx + SLOTS[i].dx, cy + SLOTS[i].dy, rot, SLOTS[i].ws, thrust);
  }

  render_hud(g, w);
}

// A contact sheet for judging the generator: every faction at one size, then a
// size ladder within one faction, each labelled with what the grid contains.
// Particles are drawn as light: sparks and embers additively, smoke with
// normal alpha so it can actually darken what is behind it.
// A star flare: one long horizontal streak, one shorter vertical spike, and a
// soft halo, all through the centre of a bright thing.
//
// This is not a light in the scene, it is the camera failing to render one, and
// it is the single most recognisable part of the reference's explosions — read
// as a sequence of sixteen frames, the fireball grows and fades but the
// horizontal streak is there from the first bright frame and reaches nearly the
// full width of the frame. Without it an explosion here is a round orange ball,
// which is what ours was.
//
// Drawn as stacked one-pixel lines rather than as a stretched quad, because
// hf_line is the only line primitive the software renderer has and a stack of
// them, each dimmer than the last, gives the soft edge a rectangle would not.
// `half` is the half-thickness in pixels and `len` the half-length.
static void streak(SDL_Renderer *ren, float cx, float cy, float dx, float dy, float len, int half, SDL_FColor c) {
  for (int k = -half; k <= half; k++) {
    // Squared falloff outward, so the streak has a bright centre line and the
    // edges of the band fade instead of stopping.
    const float t = 1.0f - (float)(k < 0 ? -k : k) / (float)(half + 1);
    const float w = t * t;
    if (w < 0.02f) continue;
    const float ox = -dy * (float)k, oy = dx * (float)k;
    hf_line(ren, cx + ox - dx * len, cy + oy - dy * len, cx + ox + dx * len, cy + oy + dy * len,
            hf_with_alpha(c, c.a * w));
  }
}

static void flash_flare(SDL_Renderer *ren, float sx, float sy, float r, float a) {
  // Grows with the flash but with a floor, so the flare appears as the
  // explosion does rather than switching on at a threshold.
  const float len = r * 2.6f;
  // The flash's own brightness falls as t squared, which is right for a puff of
  // light and too fast for the flare: measured at the staged peak, a squared
  // fade had the streak down to 5% by the time the fireball was at its best,
  // which is the opposite of the reference, where the streak is strongest while
  // the fireball is widest. The square root stretches it back out.
  const float alpha = sqrtf(a) * 0.62f;
  if (alpha < 0.02f) return;
  streak(ren, sx, sy, 1.0f, 0.0f, len, (int)(r * 0.10f) + 1, hf_rgba(255, 238, 208, alpha));
  streak(ren, sx, sy, 0.0f, 1.0f, len * 0.42f, (int)(r * 0.07f) + 1, hf_rgba(255, 244, 222, alpha * 0.8f));
}

static void draw_fx(hf_gfx *g, const hf_fx_pool *p, const hf_view *v) {
  SDL_Renderer *ren = g->ren;
  const float z = v->zoom;

  hf_blend(ren, SDL_BLENDMODE_BLEND);
  for (int i = 0; i < HF_FX_MAX; i++) {
    const hf_fx *f = &p->items[i];
    if (f->life <= 0.0f || f->kind != HF_FX_SMOKE) continue;
    const float t = f->life / f->life_max;
    float sx, sy;
    view_project(v, f->x, f->y, &sx, &sy);
    hf_blob(ren, sx, sy, f->size * z, hf_with_alpha(f->color, f->color.a * t * 0.75f),
            hf_with_alpha(f->color, 0.0f), 8);
  }

  hf_blend(ren, SDL_BLENDMODE_ADD);
  for (int i = 0; i < HF_FX_MAX; i++) {
    const hf_fx *f = &p->items[i];
    // Blood is not light: it is drawn with normal alpha, in the pass above,
    // because additive blood looks like syrup.
    if (f->life <= 0.0f || f->kind == HF_FX_SMOKE || f->kind == HF_FX_BLOOD) continue;
    const float t = f->life / f->life_max;
    const float a = t * t; // a hot, fast fade, the way sparks actually die
    float sx, sy;
    view_project(v, f->x, f->y, &sx, &sy);
    switch (f->kind) {
      case HF_FX_SPARK: {
        // Stretched along its own velocity: a streak, not a dot.
        const float sp = sqrtf(f->vx * f->vx + f->vy * f->vy);
        const float len = (1.0f + sp * 0.022f) * z;
        const float nx = sp > 1e-3f ? f->vx / sp : 0.0f;
        const float ny = sp > 1e-3f ? f->vy / sp : 0.0f;
        hf_line(ren, sx, sy, sx - nx * len, sy - ny * len, hf_with_alpha(f->color, f->color.a * a));
        break;
      }
      case HF_FX_FLASH: {
        const float rr = f->size * z;
        const float aa = f->color.a * a;
        hf_blob(ren, sx, sy, rr, hf_with_alpha(f->color, aa), hf_rgba(255, 120, 40, 0), 20);
        // A white core sitting inside the coloured body. Without it the middle
        // of a fireball is the same orange as its edge, and the reference's is
        // a warm white — it is the one part of the explosion that is hot rather
        // than merely bright, and it is most of what makes the thing read as a
        // detonation instead of a lamp.
        if (rr > 6.0f) hf_blob(ren, sx, sy, rr * 0.42f, hf_rgba(255, 250, 236, aa), hf_rgba(255, 210, 150, 0), 14);
        break;
      }
      case HF_FX_FLARE:
        // The camera failing to render a bright thing, not a bright thing: one
        // per explosion, at the centre, with its own life so it can outlast the
        // flash it belongs to. Drawn through the same streak helper the flash
        // used to call, which is why the helper is still here.
        flash_flare(ren, sx, sy, f->size * z, sqrtf(t));
        break;
      case HF_FX_ICHOR:
        // The glowing kind: a wound on something that was still alive.
        hf_blob(ren, sx, sy, f->size * z * 1.3f, hf_with_alpha(f->color, f->color.a * a),
                hf_rgba(255, 40, 60, 0), 8);
        break;
      default: // EMBER
        hf_blob(ren, sx, sy, f->size * z, hf_with_alpha(f->color, f->color.a * a), hf_rgba(255, 90, 20, 0), 8);
        break;
    }
  }

  hf_blend(ren, SDL_BLENDMODE_BLEND);

  // Blood last, in its own pass.
  //
  // It was drawn with the smoke, before the additive pass, and the muzzle
  // flashes and impact glows painted straight over it — a wound on a living
  // ship looked like a lamp. Matter occludes light, so it goes on top.
  for (int i = 0; i < HF_FX_MAX; i++) {
    const hf_fx *f = &p->items[i];
    if (f->life <= 0.0f || f->kind != HF_FX_BLOOD) continue;
    const float t = f->life / f->life_max;
    float sx, sy;
    view_project(v, f->x, f->y, &sx, &sy);
    hf_blob(ren, sx, sy, f->size * z, hf_with_alpha(f->color, f->color.a * (0.35f + 0.65f * t)),
            hf_with_alpha(f->color, f->color.a * t * 0.20f), 7);
  }
}

static void draw_debris(hf_gfx *g, const hf_debris_pool *p, const hf_view *v) {
  SDL_Renderer *ren = g->ren;
  for (int i = 0; i < HF_DEBRIS_MAX; i++) {
    const hf_debris *b = &p->items[i];
    if (!b->alive || !b->sprite) continue;
    // Fade over the last second and a half of life, so wreckage leaves rather
    // than blinking out.
    const float t = b->life < 1.5f ? b->life / 1.5f : 1.0f;
    SDL_FColor tint = HF_WHITE_F;
    tint.a = t;
    float sx, sy;
    view_project(v, b->x, b->y, &sx, &sy);
    hf_sprite_draw(ren, b->sprite, sx, sy, b->rot * 57.29578f, b->world_per_px * v->zoom, tint);
  }
}

// A ship instance: the shared or damaged artwork, its engine flames, and a
// white flash on the frame it was hit.
static void draw_ship_instance(hf_gfx *g, const hf_ship *s, const hf_view *v, float thrust) {
  SDL_Renderer *ren = g->ren;
  const hf_ship_design *d = s->design;
  const hf_sprite *sp = hf_ship_sprite(s);
  if (!d || !sp) return;

  const float world_scale = v->zoom;
  float cx, cy;
  view_project(v, s->x, s->y, &cx, &cy);
  const float rot_deg = s->rot * 57.29578f;
  const float spr_scale = world_scale * d->world_per_px;

  hf_blend(ren, SDL_BLENDMODE_ADD);
  for (int n = 0; n < d->n_mods; n++) {
    const hf_module *m = &d->mods[n];
    if (m->kind != HF_CELL_ENGINE || !s->alive[n]) continue;
    float ax, ay;
    rot_pt(0.0f, 1.0f, rot_deg, &ax, &ay);
    float px, py;
    rot_pt(m->wx, m->wy + d->cell * 0.5f, rot_deg, &px, &py);
    const float ex = cx + px * world_scale, ey = cy + py * world_scale;
    const float len = d->cell * (2.2f + 1.6f * thrust) * world_scale;
    const float wid = d->cell * 0.42f * world_scale * (0.75f + 0.35f * thrust);
    hf_plume(ren, ex, ey, ax, ay, len, wid, hf_rgba(255, 138, 40, 150), 12);
    hf_plume(ren, ex, ey, ax, ay, len * 0.5f, wid * 0.6f, hf_rgba(255, 226, 168, 190), 10);
  }
  hf_blend(ren, SDL_BLENDMODE_BLEND);

  hf_sprite_draw(ren, sp, cx, cy, rot_deg, spr_scale, HF_WHITE_F);

  if (s->flash > 0.0f) {
    SDL_FColor hit = HF_WHITE_F;
    hit.a = s->flash * 0.55f;
    hf_blend(ren, SDL_BLENDMODE_ADD);
    hf_sprite_draw(ren, sp, cx, cy, rot_deg, spr_scale, hit);
    hf_blend(ren, SDL_BLENDMODE_BLEND);
  }
}


// A colour at an alpha, scaled by the round's own fade. Same signature as
// hf_with_alpha, and next to draw_projectiles because that is the only caller:
// a round is the only thing in the game that fades with its own life.
static SDL_FColor faded(SDL_FColor c, float a) {
  c.a = a * c.a;
  return c;
}

static void draw_projectiles(hf_gfx *g, const hf_proj_pool *p, const hf_view *v) {
  SDL_Renderer *ren = g->ren;
  hf_blend(ren, SDL_BLENDMODE_ADD);

  for (int i = 0; i < HF_PROJ_MAX; i++) {
    const hf_proj *b = &p->items[i];
    if (!b->alive) continue;

    float sx, sy;
    view_project(v, b->x, b->y, &sx, &sy);
    const float z = v->zoom;
    const float sp = sqrtf(b->vx * b->vx + b->vy * b->vy) + 1e-3f;
    const float ux = b->vx / sp, uy = b->vy / sp;

    // How large a round is drawn, as a fraction of its collision radius. The
    // long explanation is in shot_fx.gd next to ROUND_DRAW, and the measurement
    // behind it is in docs/reference.md §4: the bright core of a round is
    // already the right size in both games and the glow drawn around it is not,
    // so the glow is what shrinks. Every shape below is a multiple of this, so
    // one factor cannot leave one of them out — and the two hard-coded lengths
    // in the style switch are not multiples of it and are deliberately not
    // scaled, because length is the one dimension the reference has more of
    // than we do.
    //
    // This is the second renderer and it has to agree with the first: the same
    // change is in shot_fx.gd, and a screenshot of one against the other is the
    // only thing that keeps them honest.
    // Two scales, not one: the kinetic styles are shrunk again, so a bullet, a
    // needle and a railgun slug are drawn as rounds and the energy styles keep
    // the size the measurement gave them. hf_proj_draw_scale owns which is
    // which, next to the style list in projectile.h, and shot_fx.gd reads the
    // same two numbers out of the generated layout.
    const float pr = b->radius * hf_proj_draw_scale((int)b->style);

    // Rounds fade in out of the barrel and out again at the end of their flight,
    // which is the second renderer's half of "сделай плавное затухание стрельбы
    // врагов". The fraction of its flight a round has left comes from the
    // simulation, so a slow shell and a fast needle each fade over their own last
    // fifth of the way. `pc` and `hw` below are the two colours every shape in
    // the switch is built from, with that fade already in them.
    const float flight = b->life_max > 0.0f ? b->life / b->life_max : 0.0f;
    const float fade = fminf(fmaxf(flight / 0.22f, 0.0f), fminf(1.0f, 0.35f + 0.65f * fmaxf(0.0f,
                                                                     fminf(1.0f, (1.0f - flight) / 0.06f))));
    if (fade <= 0.01f) continue;
    const SDL_FColor pc = {b->color.r, b->color.g, b->color.b, b->color.a};
    const SDL_FColor hw = {1.0f, 1.0f, 1.0f, fade};

    // The style comes first, because it is what the weapon said it was. Kind
    // alone was not enough: an ion bolt, a plasma bolt and a point-defence
    // needle are all "a bullet" to the collision code and nothing like each
    // other to the eye, and telling them apart is the whole of what a player
    // has to read in a fight.
    bool styled = true;
    switch ((hf_proj_style)b->style) {
      case HF_PROJ_STYLE_BLOOM: {
        // Plasma: a ball of light that swells as it flies, not a streak. The
        // breathing is driven by the round's own spin, so it pulses at a fixed
        // rate rather than flickering with the frame rate.
        const float pulse = 1.0f + 0.16f * sinf(b->spin * 1.7f);
        const float r = pr * z * pulse;
        hf_blob(ren, sx, sy, r * 2.6f, faded(pc, 0.22f), faded(pc, 0.0f), 14);
        hf_blob(ren, sx, sy, r * 1.5f, faded(pc, 0.45f), faded(pc, 0.0f), 12);
        hf_blob(ren, sx, sy, r * 0.7f, hw, faded(pc, 0.0f), 8);
        break;
      }
      case HF_PROJ_STYLE_ARC: {
        // Ion: a bolt rather than a streak. Three short segments hung off the
        // line of travel and jittered by the round's spin, so it crackles as
        // it goes instead of sliding along like a tracer.
        const float len = pr * z * 3.6f;
        float px = sx, py = sy;
        for (int k = 1; k <= 3; k++) {
          const float f = (float)k / 3.0f;
          const float j = sinf(b->spin * 2.7f + (float)k * 2.1f) * pr * z * 0.85f;
          const float nx = sx - ux * len * f - uy * j;
          const float ny = sy - uy * len * f + ux * j;
          hf_line(ren, px, py, nx, ny, faded(pc, 0.80f));
          px = nx;
          py = ny;
        }
        hf_blob(ren, sx, sy, pr * z * 0.9f, hw, faded(pc, 0.0f), 6);
        break;
      }
      case HF_PROJ_STYLE_CHARGE: {
        // A mine is matter, not light, so it is drawn solid — with a lamp on
        // it that blinks. The blink is the whole tell that the charge is live
        // and not a piece of someone's wreckage.
        const float blink = 0.22f + 0.78f * fmaxf(0.0f, sinf(b->spin * 1.1f));
        hf_blend(ren, SDL_BLENDMODE_BLEND);
        hf_blob(ren, sx, sy, pr * z * 0.85f, hf_rgba(58, 54, 50, 240), hf_rgba(30, 28, 26, 0), 7);
        hf_blend(ren, SDL_BLENDMODE_ADD);
        hf_blob(ren, sx, sy, pr * z * 0.5f, faded(pc, 0.30f + 0.70f * blink),
                faded(pc, 0.0f), 8);
        break;
      }
      case HF_PROJ_STYLE_NEEDLE:
        hf_line(ren, sx, sy, sx - ux * 11.0f * z, sy - uy * 11.0f * z, faded(pc, 0.90f));
        hf_blob(ren, sx, sy, pr * z * 1.4f, hw, faded(pc, 0.0f), 6);
        break;
      case HF_PROJ_STYLE_DRONE:
        hf_line(ren, sx, sy, sx - ux * 9.0f * z, sy - uy * 9.0f * z, faded(pc, 0.85f));
        hf_blob(ren, sx, sy, pr * z * 1.8f, faded(pc, 0.55f), faded(pc, 0.0f), 8);
        break;
      case HF_PROJ_STYLE_LANCE: {
        // A lance is a line rather than a dot, and its length comes from its
        // own speed, so the lance battery draws a longer one than the railgun
        // without either of them stating a length.
        const float len = (18.0f + sp * 0.022f) * z;
        hf_line(ren, sx, sy, sx - ux * len, sy - uy * len, faded(pc, 0.95f));
        hf_line(ren, sx, sy, sx - ux * len * 0.55f, sy - uy * len * 0.55f, hw);
        hf_blob(ren, sx, sy, pr * z * 1.7f, hw, faded(pc, 0.0f), 8);
        break;
      }
      default:
        styled = false;
        break;
    }
    if (styled) continue;

    switch (b->kind) {
      case HF_PROJ_SLUG: {
        // A railgun round is a line, not a dot: the length is the tell that
        // it will go through whatever it meets.
        const float len = 26.0f * z;
        hf_line(ren, sx, sy, sx - ux * len, sy - uy * len, faded(pc, 0.95f));
        hf_line(ren, sx, sy, sx - ux * len * 0.5f, sy - uy * len * 0.5f, hw);
        break;
      }
      case HF_PROJ_SHELL:
        hf_blob(ren, sx, sy, pr * z * 1.5f, faded(pc, 0.95f), hf_rgba(255, 90, 20, 0), 10);
        break;
      case HF_PROJ_MISSILE: {
        hf_line(ren, sx, sy, sx - ux * 12.0f * z, sy - uy * 12.0f * z, hf_rgba(255, 150, 60, 150));
        hf_blob(ren, sx, sy, pr * z * 1.1f, hw, hf_rgba(255, 160, 60, 0), 8);
        break;
      }
      default:
        hf_line(ren, sx, sy, sx - b->vx * 0.012f * z, sy - b->vy * 0.012f * z, faded(pc, 0.95f));
        hf_blob(ren, sx, sy, pr * z, hw, faded(pc, 0.0f), 6);
        break;
    }
  }
  hf_blend(ren, SDL_BLENDMODE_BLEND);
}

// The bracket the guns are currently working on. Without it the auto-aim is
// invisible, and the player cannot tell what the ship has decided to shoot at.
// A stroked circle. Used for the player marker, where a filled shape would
// fight with the hull it is drawing attention to.
static void ring_outline(SDL_Renderer *ren, float cx, float cy, float r, int seg, SDL_FColor c, float thickness) {
  if (seg < 6) seg = 6;
  float px = cx + r, py = cy;
  for (int i = 1; i <= seg; i++) {
    const float a = 6.2831853f * (float)i / (float)seg;
    const float nx = cx + cosf(a) * r, ny = cy + sinf(a) * r;
    if (thickness > 1.5f) {
      // Cheap thickness: a second, offset pass. A stroked path would be better
      // and is not worth a triangulator for one circle.
      hf_line(ren, px, py + thickness * 0.5f, nx, ny + thickness * 0.5f, hf_with_alpha(c, c.a * 0.55f));
    }
    hf_line(ren, px, py, nx, ny, c);
    px = nx;
    py = ny;
  }
}

// Shields, drawn over the hulls they belong to.
//
// **An intact shield is not drawn.** There is no rim, no honeycomb lattice and
// no glow around a hull that is quietly holding a field: the only thing that
// says the field is there is the flash where a round lands on it, and the
// collapse when the emitter lets go. That is the user's own note — "make the
// shield invisible for the hero and the enemies; it should flash blue where the
// round hits, not glow all the time until it is broken" — and it is also the
// honest picture of what the bubble had become: a dome drawn around every
// capital meant no dome meant anything.
//
// The flash is placed where the C side recorded the hit rather than at the
// centre of the ship: `ripples[]` keeps the impact point in the hull's own
// frame, so the flash turns with the hull, and the side the fire is coming from
// can be read off it. This is the same drawing the Godot layer does, and it is
// the same decision — an intact field costs one loop over four records and
// nothing else.
static void draw_shield_events(SDL_Renderer *ren, const hf_view *v, const hf_ship *s, float r, SDL_FColor base) {
  const float brk = s->shield_break;
  const bool rising = s->shield_state == HF_SHIELD_RISING;
  const float frac = s->shield_max > 0.0f ? s->shield / s->shield_max : 0.0f;

  bool any = brk > 0.0f || rising;
  for (int i = 0; i < HF_SHIELD_RIPPLES; i++) {
    if (s->ripples[i].power > 0.0f && s->ripples[i].age < 1.0f) any = true;
  }
  if (!any) return;

  float sx, sy;
  view_project(v, s->x, s->y, &sx, &sy);

  const float c = cosf(s->rot), sn = sinf(s->rot);
  hf_blend(ren, SDL_BLENDMODE_ADD);

  // The flash, one per live ripple, at the point the round stopped. Blue on
  // purpose: it is the event, and the shield's health ramp is the situation.
  for (int i = 0; i < HF_SHIELD_RIPPLES; i++) {
    const hf_shield_ripple *rip = &s->ripples[i];
    if (rip->age >= 1.0f || rip->power <= 0.0f) continue;
    const float px = sx + (rip->lx * c - rip->ly * sn) * v->zoom;
    const float py = sy + (rip->lx * sn + rip->ly * c) * v->zoom;
    const float strength = fminf(1.0f, rip->power) * (1.0f - rip->age);
    const float bloom = r * (0.20f + 0.30f * rip->age);
    hf_blob(ren, px, py, bloom, hf_rgba(70, 150, 255, (uint8_t)(strength * 90.0f)), hf_rgba(40, 110, 255, 0), 14);
    hf_blob(ren, px, py, bloom * 0.45f, hf_rgba(235, 248, 255, (uint8_t)(strength * 200.0f)),
            hf_rgba(90, 180, 255, (uint8_t)(strength * 60.0f)), 12);
  }

  // Coming back: a rim that follows the charge, so a hull whose field is down
  // reads differently from a hull that never had one.
  if (rising) {
    ring_outline(ren, sx, sy, r * (0.45f + 0.55f * frac), 26, hf_with_alpha(base, 0.16f + 0.28f * frac),
                 1.0f + 1.2f * frac);
  }

  // The collapse itself: the field dragged inward and thrown off, which is the
  // one moment in a fight the player must not miss.
  if (brk > 0.0f) {
    ring_outline(ren, sx, sy, r * (1.0f + (1.0f - brk) * 0.9f), 24, hf_with_alpha(base, brk * 0.8f), 2.0f);
    ring_outline(ren, sx, sy, r * (0.55f + 0.45f * brk), 24, hf_rgba(255, 214, 170, (uint8_t)(brk * 130.0f)),
                 1.5f);
  }

  hf_blend(ren, SDL_BLENDMODE_BLEND);
}

// Every field in the battle that has something to say, in one pass after the
// hulls: a flash at the point a round stopped has to be over the ship it
// stopped on, and the old bubble was drawn under the player and over the
// enemies, which is two answers to one question.
static void draw_shield_flashes(hf_gfx *g, const hf_battle *b, const hf_view *v) {
  for (int i = 0; i < HF_ENEMY_MAX; i++) {
    const hf_enemy *e = &b->enemies.items[i];
    if (!e->alive || e->ship.destroyed) continue;
    if (!hf_ship_shield_visible(&e->ship)) continue;
    const bool boss = e->tier == HF_TIER_BOSS;
    draw_shield_events(g->ren, v, &e->ship, (e->ship.design->length * 0.5f + 13.0f) * v->zoom,
                       boss ? hf_rgb(255, 170, 120) : HF_CYAN_F);
  }
  if (!b->player.destroyed && hf_ship_shield_visible(&b->player)) {
    draw_shield_events(g->ren, v, &b->player, (b->player.design->length * 0.5f + 13.0f) * v->zoom, HF_CYAN_F);
  }
}

// Muzzle flashes.
//
// The weapon struct has carried a decaying `flash` since the first weapons
// were written and nothing ever drew it, which is why firing looked like
// rounds appearing out of a quiet hull. Each flash is drawn at the hardpoint
// the shot actually left from, so a ship with four guns reads as a ship with
// four guns.
static void draw_muzzle_flashes(hf_gfx *g, const hf_battle *b, const hf_view *v) {
  SDL_Renderer *ren = g->ren;
  const hf_ship_design *d = &b->player_design;

  hf_blend(ren, SDL_BLENDMODE_ADD);
  for (int i = 0; i < b->n_weapons; i++) {
    const hf_weapon *w = &b->weapons[i];
    if (w->flash <= 0.0f) continue;
    const hf_weapon_def *def = &HF_WEAPONS[w->id];
    const float t = w->flash;

    // Calibre: the size follows the round the gun fires rather than the size
    // of the ship carrying it, so a fighter with a plasma cannon still looks
    // like it is carrying something enormous.
    const float cal = 4.0f + def->radius * 1.5f + def->damage * 0.05f;
    const SDL_FColor hot = hf_rgb(def->rgb[0], def->rgb[1], def->rgb[2]);

    // The hardpoints, so the flash is where the barrel is. Only the barrel
    // that actually fired gets the full flash; the rest get a quarter of it,
    // which is what keeps a two-gun hull reading as two guns rather than as
    // one lamp with two bulbs.
    int shown = 0;
    for (int m = 0; m < d->n_mods && shown < 4; m++) {
      if (d->mods[m].kind != HF_CELL_WEAPON) continue;
      if (!b->player.alive[m]) continue;
      const bool fired = ((int)w->muzzle == shown);
      shown++;

      float ox, oy;
      rot_pt(d->mods[m].wx, d->mods[m].wy, b->player.rot * 57.29578f, &ox, &oy);
      float sx, sy;
      view_project(v, b->player.x + ox, b->player.y + oy, &sx, &sy);

      const float f = fired ? t : t * 0.25f;
      const float r = (cal + cal * 1.6f * f) * v->zoom;

      switch ((hf_spread_pattern)def->pattern) {
        case HF_SPREAD_CONE:
          if (def->pellets > 1) {
            // A fan of light down the cone the pellets just went down.
            for (int k = -1; k <= 1; k++) {
              const float a = w->aim + (float)k * def->spread_rad * 0.75f;
              const float rr = r * (k == 0 ? 1.0f : 0.62f);
              hf_blob(ren, sx + cosf(a) * 7.0f * v->zoom, sy + sinf(a) * 7.0f * v->zoom, rr,
                      hf_with_alpha(hot, 0.75f * f), hf_with_alpha(hot, 0.0f), 8);
            }
          } else {
            hf_blob(ren, sx, sy, r, hf_with_alpha(hot, 0.85f * f), hf_with_alpha(hot, 0.0f), 10);
          }
          break;
        case HF_SPREAD_RING:
        case HF_SPREAD_STAR: {
          // The ring the rounds just left on.
          const int n = def->pellets > 6 ? 8 : 5;
          for (int k = 0; k < n; k++) {
            const float a = 6.2831853f * (float)k / (float)n + w->aim;
            hf_blob(ren, sx + cosf(a) * r * 1.1f, sy + sinf(a) * r * 1.1f, r * 0.45f,
                    hf_with_alpha(hot, 0.75f * f), hf_with_alpha(hot, 0.0f), 7);
          }
          hf_blob(ren, sx, sy, r * 0.8f, HF_WHITE_F, hf_with_alpha(hot, 0.0f), 8);
          break;
        }
        case HF_SPREAD_LANCE:
        case HF_SPREAD_RIPPLE: {
          // A lance, down the line the queue is already travelling.
          const float len = r * (1.0f + (float)def->pellets * 0.55f);
          hf_line(ren, sx, sy, sx + cosf(w->aim) * len, sy + sinf(w->aim) * len, hf_with_alpha(hot, 0.75f * f));
          hf_blob(ren, sx, sy, r, HF_WHITE_F, hf_with_alpha(hot, 0.0f), 8);
          break;
        }
        case HF_SPREAD_SCATTER: {
          // Crude: one big, off-centre flash. The offset walks with the volley
          // counter rather than with any random stream, because the renderer
          // must never draw from the simulation's RNG — doing so would make
          // the frame rate part of the simulation.
          const float wob = sinf((float)w->volleys * 2.1f) * r * 0.35f;
          hf_blob(ren, sx + wob, sy - wob * 0.6f, r * 1.35f, hf_with_alpha(hot, 0.8f * f), hf_with_alpha(hot, 0.0f),
                  9);
          break;
        }
        default:
          hf_blob(ren, sx, sy, r, hf_with_alpha(hot, 0.85f * f), hf_with_alpha(hot, 0.0f), 10);
          break;
      }
      if (fired) {
        hf_blob(ren, sx, sy, r * 0.42f, hf_rgba(255, 250, 230, (int)(235.0f * f)), hf_rgba(255, 220, 160, 0), 8);
      }
    }
  }
  hf_blend(ren, SDL_BLENDMODE_BLEND);
}

// A blast front is not drawn. See the same note in the Godot renderer: the
// front is real in the simulation — it shoves hulls and sweeps rounds out of
// the air — but two concentric arcs expanding from the centre read as a ripple
// in water, and the fireball under it is already saying what happened. What is
// left of this function's subject is the light, which the blast itself carries.

// The player marker.
//
// In a swarm game the first problem is finding yourself. The player's hull is
// the same size and roughly the same colour as the things trying to kill it,
// and the camera centring on it is not enough once a dozen hulls are on top of
// it — the frame above was genuinely hard to read without this.
static void draw_player_marker(hf_gfx *g, const hf_battle *b, const hf_view *v) {
  float sx, sy;
  view_project(v, b->player.x, b->player.y, &sx, &sy);
  const float r = (b->player.design->length * 0.5f + 10.0f) * v->zoom;
  ring_outline(g->ren, sx, sy, r, 22, hf_with_alpha(HF_AMBER_F, 0.42f), 1.0f);

  // A short tick off each corner, so the ring reads as a reticle at a glance
  // rather than as another hull's outline.
  const SDL_FColor c = hf_with_alpha(HF_AMBER_F, 0.75f);
  const float t = r * 0.34f;
  hf_fill_rect(g->ren, (SDL_FRect){sx - r - 3, sy - t * 0.5f, 3, t}, c);
  hf_fill_rect(g->ren, (SDL_FRect){sx + r, sy - t * 0.5f, 3, t}, c);
  hf_fill_rect(g->ren, (SDL_FRect){sx - t * 0.5f, sy - r - 3, t, 3}, c);
  hf_fill_rect(g->ren, (SDL_FRect){sx - t * 0.5f, sy + r, t, 3}, c);
}

static void draw_target_bracket(hf_gfx *g, const hf_battle *b, const hf_view *v) {
  const int near = hf_battle_nearest_enemy(b, b->player.x, b->player.y, 1400.0f);
  if (near < 0) return;
  const hf_ship *t = &b->enemies.items[near].ship;

  float sx, sy;
  view_project(v, t->x, t->y, &sx, &sy);
  const float r = (t->design->length * 0.5f + 14.0f) * v->zoom;

  const SDL_FColor c = hf_with_alpha(HF_RED_F, 0.55f);
  const float seg = r * 0.42f;
  // Four corners, drawn rather than closed: a full box competes with the hull.
  hf_fill_rect(g->ren, (SDL_FRect){sx - r, sy - r, seg, 1.5f}, c);
  hf_fill_rect(g->ren, (SDL_FRect){sx - r, sy - r, 1.5f, seg}, c);
  hf_fill_rect(g->ren, (SDL_FRect){sx + r - seg, sy - r, seg, 1.5f}, c);
  hf_fill_rect(g->ren, (SDL_FRect){sx + r - 1.5f, sy - r, 1.5f, seg}, c);
  hf_fill_rect(g->ren, (SDL_FRect){sx - r, sy + r - 1.5f, seg, 1.5f}, c);
  hf_fill_rect(g->ren, (SDL_FRect){sx - r, sy + r - seg, 1.5f, seg}, c);
  hf_fill_rect(g->ren, (SDL_FRect){sx + r - seg, sy + r - 1.5f, seg, 1.5f}, c);
  hf_fill_rect(g->ren, (SDL_FRect){sx + r - 1.5f, sy + r - seg, 1.5f, seg}, c);
}

// Elites and bosses get a marker, because a player has to be able to pick the
// dangerous hull out of a swarm at a glance. Without it an elite is just
// another ship that inexplicably takes ten times as long to kill.
static void draw_threat_markers(hf_gfx *g, const hf_battle *b, const hf_view *v) {
  SDL_Renderer *ren = g->ren;
  for (int i = 0; i < HF_ENEMY_MAX; i++) {
    const hf_enemy *e = &b->enemies.items[i];
    if (!e->alive || e->ship.destroyed || e->tier == HF_TIER_NORMAL) continue;

    float sx, sy;
    view_project(v, e->ship.x, e->ship.y, &sx, &sy);
    const bool boss = e->tier == HF_TIER_BOSS;
    const float r = (e->ship.design->length * 0.5f + (boss ? 22.0f : 9.0f)) * v->zoom;

    // Only draw the ring if it is on screen; an off-screen hull costs nothing
    // to skip and its indicator is handled separately.
    if (sx > -r && sx < (float)g->w + r && sy > -r && sy < (float)g->h + r) {
      const SDL_FColor c = boss ? hf_with_alpha(HF_RED_F, 0.9f) : hf_rgba(255, 150, 70, 160);
      ring_outline(ren, sx, sy, r, boss ? 30 : 18, c, boss ? 2.0f : 1.0f);
      if (boss) ring_outline(ren, sx, sy, r * 0.86f, 30, hf_with_alpha(HF_RED_F, 0.35f), 1.0f);
    }
  }
}

// When the boss is off screen — which it usually is, since it arrives at the
// edge of the spawning ring — an arrow on the frame edge points at it. A boss
// the player cannot find is not a boss, it is an ambush.
static void draw_boss_indicator(hf_gfx *g, const hf_battle *b, const hf_view *v) {
  if (b->boss_enemy < 0 || b->boss_enemy >= HF_ENEMY_MAX) return;
  const hf_enemy *boss = &b->enemies.items[b->boss_enemy];
  if (!boss->alive || boss->ship.destroyed) return;

  float sx, sy;
  view_project(v, boss->ship.x, boss->ship.y, &sx, &sy);
  const float margin = 46.0f;
  if (sx >= margin && sx <= (float)g->w - margin && sy >= margin && sy <= (float)g->h - margin) return;

  const float cx = (float)g->w * 0.5f, cy = (float)g->h * 0.5f;
  float dx = sx - cx, dy = sy - cy;
  const float len = sqrtf(dx * dx + dy * dy) + 1e-3f;
  dx /= len;
  dy /= len;
  // Clamp the indicator onto the frame edge, inset so it never sits under the
  // HUD panels.
  const float hw = cx - margin, hh = cy - margin;
  const float scale = fminf(hw / (fabsf(dx) + 1e-3f), hh / (fabsf(dy) + 1e-3f));
  const float ix = cx + dx * scale, iy = cy + dy * scale;

  const float a = atan2f(dy, dx);
  for (int k = -1; k <= 1; k++) {
    const float aa = a + 3.14159265f + (float)k * 0.42f;
    hf_line(g->ren, ix, iy, ix + cosf(aa) * 15.0f, iy + sinf(aa) * 15.0f, hf_with_alpha(HF_RED_F, 0.85f));
  }
  hf_text_center(g->ren, g->font, ix, iy - 6.0f, hf_boss_name(boss->boss_index), hf_with_alpha(HF_RED_F, 0.8f));
}

// There is no boss health bar. There was one — a red strip across the top with
// the ship's name and its module count — and it was removed with the one in the
// Godot renderer, because a bar over a hull is a number about the ship instead
// of a state of the ship. What a boss fight has to show is the boss coming
// apart: plating gone, holes where modules were, pieces tumbling off it. The
// off-screen arrow below stays, because that is not a readout about the boss,
// it is how the player finds it at all.

// Salvage, drawn as the wreckage it is: the colour says what it is worth, so
// the player learns to cross the arena for a core and ignore scrap when it is
// dangerous to go and get it.
static void draw_loot(hf_gfx *g, const hf_battle *b, const hf_view *v) {
  SDL_Renderer *ren = g->ren;
  hf_blend(ren, SDL_BLENDMODE_ADD);
  for (int i = 0; i < HF_LOOT_MAX; i++) {
    const hf_loot *l = &b->loot.items[i];
    if (!l->alive) continue;
    float sx, sy;
    view_project(v, l->x, l->y, &sx, &sy);
    if (sx < -20.0f || sy < -20.0f || sx > (float)g->w + 20.0f || sy > (float)g->h + 20.0f) continue;

    SDL_FColor c;
    float r;
    switch (l->kind) {
      case HF_LOOT_CORE:
        c = hf_rgba(255, 220, 150, 240);
        r = 5.8f;
        break;
      case HF_LOOT_PART:
        c = hf_rgba(160, 235, 255, 232);
        r = 4.4f;
        break;
      default:
        c = hf_rgba(150, 255, 190, 225);
        r = 3.1f;
        break;
    }
    const float pulse = 0.85f + 0.15f * sinf(l->spin * 2.0f);
    hf_blob(ren, sx, sy, r * v->zoom * pulse, c, hf_with_alpha(c, 0.0f), 8);
    // A hard centre, so it reads as a solid fragment and not just a glow.
    hf_fill_rect(ren, (SDL_FRect){sx - 1.0f, sy - 1.0f, 2.0f, 2.0f}, hf_rgba(255, 255, 255, 200));
  }
  hf_blend(ren, SDL_BLENDMODE_BLEND);
}

// Strike craft.
//
// The player's escort drones are drawn as a lit square on a tether; these must
// not be, because they are not escorts and they belong to both sides. Three
// things do the work, and all three are about reading a busy screen: colour —
// amber for the player's side, red for the enemy's, the rule the rest of the
// game already follows — shape, a dart with swept wings rather than a hull, so
// nobody mistakes a wing of aircraft for a wing of ships; and an engine trail
// long enough to say which way it is going. They are drawn small on purpose. A
// screen full of nine-unit darts is a fight; a screen full of small frigates is
// a mess.
static void draw_strike_craft(hf_gfx *g, const hf_battle *b, const hf_view *v) {
  if (b->strikes.live <= 0) return;
  SDL_Renderer *ren = g->ren;

  for (int i = 0; i < HF_STRIKE_MAX; i++) {
    const hf_strike *c = &b->strikes.items[i];
    if (!c->alive) continue;

    float sx, sy;
    view_project(v, c->x, c->y, &sx, &sy);
    if (sx < -40.0f || sy < -40.0f || sx > (float)g->w + 40.0f || sy > (float)g->h + 40.0f) continue;

    const float s = 11.0f * v->zoom;
    const float fx = sinf(c->rot), fy = -cosf(c->rot);
    const float px = -fy, py = fx;
    const SDL_FColor body = c->from_player ? hf_rgb(255, 202, 112) : hf_rgb(255, 112, 92);
    const SDL_FColor core = c->from_player ? hf_rgba(255, 244, 214, 235) : hf_rgba(255, 208, 200, 235);
    const float sp = sqrtf(c->vx * c->vx + c->vy * c->vy) + 1e-3f;

    // The exhaust, under the airframe and additive so it reads as light.
    hf_blend(ren, SDL_BLENDMODE_ADD);
    const float tail = s * (1.2f + 0.7f * fminf(1.0f, sp / 260.0f));
    hf_line(ren, sx, sy, sx - c->vx / sp * tail, sy - c->vy / sp * tail, hf_with_alpha(body, 0.5f));
    hf_blob(ren, sx - fx * s * 0.5f, sy - fy * s * 0.5f, s * 0.5f, hf_with_alpha(core, 0.55f),
            hf_with_alpha(body, 0.0f), 8);
    hf_blend(ren, SDL_BLENDMODE_BLEND);

    // The airframe: a filled delta with swept wings.
    //
    // Filled, not outlined. The first version was three lines — two wings and a
    // spine — and at twenty pixels on a dark sky it read as a scratch on the
    // screen rather than as an aircraft. A solid body with bright leading edges
    // and a dark trailing edge is the least that survives being small.
    // An arrowhead: the wings sweep *back* past the tail, so the rear of the
    // shape is a notch rather than a point. That notch is the whole reason the
    // thing reads as an aircraft at twenty pixels — the first two versions were a
    // wireframe V and then a diamond, and both of them read as a scratch and as a
    // small square respectively. Swept wings are the one silhouette nothing else
    // on this battlefield has.
    const float nx = sx + fx * s, ny = sy + fy * s;
    const float wx = sx - fx * s * 0.75f, wy = sy - fy * s * 0.75f;
    const float span = s * 0.75f;
    const float bx = sx - fx * s * 0.30f, by = sy - fy * s * 0.30f;
    const SDL_FPoint air[4] = {
        {nx, ny},
        {wx + px * span, wy + py * span},
        {bx, by},
        {wx - px * span, wy - py * span},
    };
    hf_lit_poly(ren, air, 4, c->from_player ? hf_rgb(104, 84, 52) : hf_rgb(104, 46, 42), -0.6f, -0.8f);
    hf_line(ren, nx, ny, air[1].x, air[1].y, core);
    hf_line(ren, nx, ny, air[3].x, air[3].y, core);
    hf_line(ren, air[1].x, air[1].y, bx, by, body);
    hf_line(ren, air[3].x, air[3].y, bx, by, body);
    hf_fill_rect(ren, (SDL_FRect){sx - 1.0f, sy - 1.0f, 2.0f, 2.0f}, core);
  }
}

// The player's escort, and the short-lived lights left by the beam and the arc.
static void draw_drones_and_shotfx(hf_gfx *g, const hf_battle *b, const hf_view *v) {
  SDL_Renderer *ren = g->ren;

  for (int i = 0; i < b->n_drones; i++) {
    const hf_drone *d = &b->drones[i];
    if (!d->alive) continue;
    const float wx = b->player.x + cosf(d->angle) * d->radius;
    const float wy = b->player.y + sinf(d->angle) * d->radius;
    float sx, sy;
    view_project(v, wx, wy, &sx, &sy);
    const float r = 5.0f * v->zoom;
    hf_blob(ren, sx, sy, r, hf_rgba(200, 255, 210, 210), hf_rgba(80, 160, 120, 0), 8);
    hf_fill_rect(ren, (SDL_FRect){sx - r * 0.5f, sy - r * 0.5f, r, r}, hf_rgba(220, 255, 230, 230));
    // A thin tether, so it is obvious the drone belongs to the player.
    float px, py;
    view_project(v, b->player.x, b->player.y, &px, &py);
    hf_line(ren, px, py, sx, sy, hf_rgba(140, 220, 170, 40));
  }

  hf_blend(ren, SDL_BLENDMODE_ADD);
  for (int i = 0; i < HF_SHOTFX_MAX; i++) {
    const hf_shotfx *f = &b->shotfx[i];
    if (!f->alive) continue;
    const float t = f->life / f->life_max;
    float x0, y0, x1, y1;
    view_project(v, f->x0, f->y0, &x0, &y0);
    view_project(v, f->x1, f->y1, &x1, &y1);

    if (f->kind == HF_SHOTFX_BEAM) {
      hf_line(ren, x0, y0, x1, y1, hf_with_alpha(f->color, 0.85f * t));
      hf_line(ren, x0, y0, x1, y1, hf_with_alpha(HF_WHITE_F, 0.7f * t));
      hf_line(ren, x0, y0 - 1.5f, x1, y1 - 1.5f, hf_with_alpha(f->color, 0.30f * t));
      hf_line(ren, x0, y0 + 1.5f, x1, y1 + 1.5f, hf_with_alpha(f->color, 0.30f * t));
    } else {
      // An arc is drawn as a zigzag rather than a straight line: lightning that
      // goes in a straight line reads as a laser, which is a different weapon.
      const int segs = 7;
      float px = x0, py = y0;
      for (int k = 1; k <= segs; k++) {
        const float u = (float)k / (float)segs;
        const float jitter = (k == segs) ? 0.0f : sinf(u * 21.0f) * 7.0f;
        const float nx = x0 + (x1 - x0) * u + jitter;
        const float ny = y0 + (y1 - y0) * u - jitter;
        hf_line(ren, px, py, nx, ny, hf_with_alpha(f->color, 0.9f * t));
        px = nx;
        py = ny;
      }
    }
  }
  hf_blend(ren, SDL_BLENDMODE_BLEND);
}

// Chests on the field: a lit box that turns, which is enough to make a player
// cross the arena for it.
static void draw_chests(hf_gfx *g, const hf_battle *b, const hf_view *v) {
  SDL_Renderer *ren = g->ren;
  for (int i = 0; i < HF_CHEST_MAX; i++) {
    const hf_chest *c = &b->chests.items[i];
    if (!c->alive) continue;
    float sx, sy;
    view_project(v, c->x, c->y, &sx, &sy);
    if (sx < -30.0f || sy < -30.0f || sx > (float)g->w + 30.0f || sy > (float)g->h + 30.0f) continue;

    // A pulse wide enough to catch the eye across a busy screen, which is the
    // entire job of the object.
    const float pulse = 0.75f + 0.25f * sinf(c->spin * 2.2f);
    const float r = 14.0f * v->zoom * pulse;
    hf_blend(ren, SDL_BLENDMODE_ADD);
    hf_blob(ren, sx, sy, r * 1.9f, hf_rgba(255, 200, 90, 70), hf_rgba(255, 140, 40, 0), 14);
    hf_blend(ren, SDL_BLENDMODE_BLEND);

    const float half = 8.0f * v->zoom;
    const float wobble = sinf(c->spin * 1.6f) * half * 0.25f;
    hf_fill_rect(ren, (SDL_FRect){sx - half + wobble, sy - half, half * 2, half * 2}, hf_rgb(58, 42, 22));
    hf_rect_outline(ren, (SDL_FRect){sx - half + wobble, sy - half, half * 2, half * 2}, 1.5f, hf_rgb(255, 196, 90));
    hf_fill_rect(ren, (SDL_FRect){sx - half + wobble, sy - 2.0f, half * 2, 4.0f}, hf_rgb(255, 216, 130));
    hf_text_center(ren, g->font, sx, sy + half + 6.0f, c->rolls > 1 ? "CRATE" : "CHEST",
                   hf_with_alpha(HF_AMBER_F, 0.8f));
  }
}

// ── the chest screen ─────────────────────────────────────────────────────────
//
// The casino. Everything about this screen is arranged to make the player wait
// for the result: the world is gone, the box is in the middle, and each item
// spins through names before it settles. A chest that resolved instantly would
// be a shopping list, and the whole reason the loop works is that it is not
// one.

// A name to flicker past while the reels are turning.
static const char *flicker_name(uint64_t tick, int slot) {
  static const char *FAKE[] = {"???", "??", ".....", "??", "???", "??"};
  return FAKE[(tick * 7u + (uint64_t)slot * 13u) % 6u];
}

static void draw_chest_screen(hf_gfx *g, const hf_battle *b) {
  SDL_Renderer *ren = g->ren;
  const int W = g->w, H = g->h;
  const hf_chest_loot *L = &b->open_loot;
  char buf[128];

  hf_blend(ren, SDL_BLENDMODE_BLEND);
  hf_fill_rect(ren, (SDL_FRect){0, 0, (float)W, (float)H}, hf_rgba(4, 5, 11, 224));

  const int total = L->n + (L->evolved ? 1 : 0);

  // ── the box, which shakes harder the closer the next reveal is
  {
    const float next_lock = (float)b->open_shown * 0.95f + 0.62f;
    const float until = next_lock - b->open_t;
    const float agitation = (until > 0.0f && until < 0.35f) ? (1.0f - until / 0.35f) : 0.0f;
    const float shake = agitation * 7.0f;
    hf_rng jr;
    hf_rng_seed(&jr, (uint64_t)(b->open_t * 1000.0f) ^ (uint64_t)total, 0x9b);
    const float cx = (float)W * 0.5f + hf_rng_spread(&jr, shake);
    const float cy = 96.0f + hf_rng_spread(&jr, shake);
    const float hw = 30.0f;

    hf_blend(ren, SDL_BLENDMODE_ADD);
    hf_blob(ren, cx, cy, 90.0f + agitation * 40.0f, hf_rgba(255, 190, 80, 60 + (int)(agitation * 120.0f)),
            hf_rgba(255, 120, 30, 0), 20);
    hf_blend(ren, SDL_BLENDMODE_BLEND);

    hf_fill_rect(ren, (SDL_FRect){cx - hw, cy - hw, hw * 2, hw * 2}, hf_rgb(52, 38, 20));
    hf_rect_outline(ren, (SDL_FRect){cx - hw, cy - hw, hw * 2, hw * 2}, 2.0f, hf_rgb(255, 200, 100));
    hf_fill_rect(ren, (SDL_FRect){cx - hw, cy - 3.0f, hw * 2, 6.0f}, hf_rgb(255, 220, 140));
    hf_fill_rect(ren, (SDL_FRect){cx - 4.0f, cy - hw, 8.0f, hw * 2}, hf_rgb(255, 220, 140));

    hf_text_center(ren, g->font, (float)W * 0.5f, 150.0f, "SALVAGE CRATE", hf_with_alpha(HF_AMBER_F, 0.75f));
    snprintf(buf, sizeof buf, "%d ITEM%s", total, total == 1 ? "" : "S");
    hf_text_center(ren, g->font, (float)W * 0.5f, 164.0f, buf, hf_with_alpha(HF_WHITE_F, 0.45f));
  }

  // ── the reveal, one item at a time
  const float row_h = 52.0f;
  float y = 200.0f;
  for (int i = 0; i < total; i++) {
    const bool is_evo = L->evolved && i == 0;
    const hf_card *c = is_evo ? NULL : &L->items[i - (L->evolved ? 1 : 0)];

    const float spin_end = (float)i * 0.95f + 0.62f;
    const bool locked = b->open_shown > i;
    const bool spinning = !locked && b->open_t >= spin_end - 0.62f;

    const float w = fminf((float)W * 0.5f, 560.0f);
    const SDL_FRect r = {((float)W - w) * 0.5f, y, w, row_h - 8.0f};

    SDL_FColor accent = hf_rgb(70, 74, 86);
    const char *title = "";
    const char *sub = "";

    // Nothing shows its real name until it locks — including the jackpot. The
    // first version announced the evolution while the reels were still
    // turning, which throws away the only moment the screen exists for.
    if (is_evo && locked) {
      const hf_weapon_def *d = &HF_WEAPONS[L->evolved_to];
      accent = hf_rgb(255, 214, 110);
      title = d->name;
      sub = "EVOLUTION";
    } else if (is_evo) {
      accent = spinning ? hf_rgb(150, 140, 110) : hf_rgb(60, 64, 74);
      title = spinning ? flicker_name(b->tick, i) : "";
      sub = spinning ? "....." : "";
    } else if (locked) {
      if (c->kind == HF_CARD_PASSIVE) {
        const hf_passive_def *d = &HF_PASSIVES[c->id];
        accent = hf_rgb(d->rgb[0], d->rgb[1], d->rgb[2]);
        title = d->name;
        sub = "SHIP MODULE";
      } else {
        const hf_weapon_def *d = &HF_WEAPONS[c->id];
        accent = hf_rarity_color((hf_rarity)d->rarity);
        title = d->name;
        sub = hf_rarity_name((hf_rarity)d->rarity);
      }
    } else if (spinning) {
      accent = hf_rgb(120, 124, 140);
      title = flicker_name(b->tick, i);
      sub = ".....";
    } else {
      accent = hf_rgb(60, 64, 74);
      title = "";
      sub = "";
    }

    // A lock flashes: the frame the item settles is the frame the player has
    // been waiting for, and it has to be unmissable.
    const float flash = (locked && b->open_flash > 0.0f && b->open_shown == i + 1) ? b->open_flash : 0.0f;

    hf_fill_rect(ren, r, hf_rgba(10, 13, 22, 226));
    hf_rect_outline(ren, r, 1.5f, accent);
    if (flash > 0.0f) {
      hf_blend(ren, SDL_BLENDMODE_ADD);
      hf_fill_rect(ren, r, hf_with_alpha(accent, flash * 0.45f));
      hf_blend(ren, SDL_BLENDMODE_BLEND);
    }

    if (locked || spinning) {
      hf_text(ren, g->font_big, r.x + 16, r.y + 8, title, locked ? HF_WHITE_F : hf_with_alpha(accent, 0.7f));
      hf_text(ren, g->font, r.x + 16, r.y + 30, sub, hf_with_alpha(accent, 0.9f));
      if (is_evo && locked) {
        hf_text_right(ren, g->font, r.x + r.w - 16, r.y + 8, "WEAPON EVOLVED", HF_AMBER_F);
        snprintf(buf, sizeof buf, "was %s", HF_WEAPONS[L->evolved_from].name);
        hf_text_right(ren, g->font, r.x + r.w - 16, r.y + 30, buf, hf_with_alpha(HF_WHITE_F, 0.5f));
      }
    }
    y += row_h;
  }

  // ── the prompt
  if (b->open_choosing) {
    const bool mod = b->pending_mod < HF_WMOD_COUNT;
    hf_text_center(ren, g->font_big, (float)W * 0.5f, (float)H - 96.0f,
                   mod ? "WHICH GUN GETS IT?" : "FIT IT WHERE?", HF_AMBER_F);
    if (mod) {
      snprintf(buf, sizeof buf, "%s — PRESS 1-6 TO PICK A HARDPOINT", HF_WMODS[b->pending_mod].name);
    } else {
      snprintf(buf, sizeof buf, "PRESS 1-6 TO PICK A HARDPOINT");
    }
    hf_text_center(ren, g->font, (float)W * 0.5f, (float)H - 72.0f, buf, hf_with_alpha(HF_WHITE_F, 0.7f));
  } else if (b->open_done) {
    hf_text_center(ren, g->font, (float)W * 0.5f, (float)H - 84.0f, "SPACE TO CONTINUE",
                   hf_with_alpha(HF_AMBER_F, 0.8f));
  } else {
    hf_text_center(ren, g->font, (float)W * 0.5f, (float)H - 84.0f, "SPACE TO HURRY IT ALONG",
                   hf_with_alpha(HF_WHITE_F, 0.4f));
  }
}

// The level-up screen.
//
// This is the only moment the run stops and asks the player something, so it
// gets the whole frame: everything else is dimmed, and the three offers are
// the only bright things on screen.
static void draw_card_screen(hf_gfx *g, const hf_battle *b) {
  SDL_Renderer *ren = g->ren;
  const int W = g->w, H = g->h;

  hf_blend(ren, SDL_BLENDMODE_BLEND);
  hf_fill_rect(ren, (SDL_FRect){0, 0, (float)W, (float)H}, hf_rgba(4, 6, 12, 205));

  char buf[128];
  snprintf(buf, sizeof buf, "LEVEL %d", b->level);
  hf_text_center(ren, g->font_big, (float)W * 0.5f, (float)H * 0.16f, buf, HF_AMBER_F);
  hf_text_center(ren, g->font, (float)W * 0.5f, (float)H * 0.16f + 26.0f,
                 b->pending_levels > 1 ? "FIT A MODULE  (MORE WAITING)" : "FIT A MODULE",
                 hf_with_alpha(HF_WHITE_F, 0.6f));

  const float card_w = fminf((float)W * 0.26f, 330.0f);
  const float card_h = 208.0f;
  const float gap = 22.0f;
  const float total = card_w * 3.0f + gap * 2.0f;
  const float x0 = ((float)W - total) * 0.5f;
  const float y0 = (float)H * 0.30f;

  for (int i = 0; i < HF_CARD_CHOICES; i++) {
    const hf_card *c = &b->cards[i];
    const SDL_FRect r = {x0 + (card_w + gap) * (float)i, y0, card_w, card_h};

    const char *title = "?";
    const char *sub = "";
    const char *desc = "";
    SDL_FColor accent = HF_AMBER_F;

    switch (c->kind) {
      case HF_CARD_WEAPON_NEW: {
        const hf_weapon_def *d = &HF_WEAPONS[c->id];
        title = d->name;
        sub = "NEW WEAPON";
        accent = hf_rgb(d->rgb[0], d->rgb[1], d->rgb[2]);
        desc = "takes a free hardpoint";
        break;
      }
      case HF_CARD_WEAPON_UP: {
        const hf_weapon_def *d = &HF_WEAPONS[c->id];
        title = d->name;
        sub = "WEAPON UPGRADE";
        accent = hf_rgb(d->rgb[0], d->rgb[1], d->rgb[2]);
        desc = "more damage, faster cycle";
        break;
      }
      case HF_CARD_WEAPON_MOD: {
        // The one card that is not an answer by itself: taking it opens the
        // picker, so the card says "a gun of your choosing" instead of pretending
        // to be about the whole ship.
        const hf_wmod_def *d = &HF_WMODS[c->id];
        title = d->name;
        sub = "ELEMENTAL MOD";
        accent = hf_rgb(d->rgb[0], d->rgb[1], d->rgb[2]);
        desc = d->desc;
        break;
      }
      default: {
        const hf_passive_def *d = &HF_PASSIVES[c->id];
        title = d->name;
        sub = "SHIP MODULE";
        accent = hf_rgb(d->rgb[0], d->rgb[1], d->rgb[2]);
        desc = d->desc;
        break;
      }
    }

    hf_panel(ren, r, hf_rgba(8, 11, 20, 235), accent);
    hf_fill_rect(ren, (SDL_FRect){r.x + 1, r.y + 1, r.w - 2, 3}, accent);

    hf_text(ren, g->font, r.x + 14, r.y + 14, sub, hf_with_alpha(accent, 0.85f));

    // Long names get wrapped by hand; the font has no layout engine and does
    // not need one for two lines.
    if (strlen(title) > 20) {
      char a[24], rest[40];
      snprintf(a, sizeof a, "%.19s", title);
      snprintf(rest, sizeof rest, "%s", title + 19);
      hf_text(ren, g->font_big, r.x + 14, r.y + 34, a, HF_WHITE_F);
      hf_text(ren, g->font_big, r.x + 14, r.y + 54, rest, HF_WHITE_F);
    } else {
      hf_text(ren, g->font_big, r.x + 14, r.y + 34, title, HF_WHITE_F);
    }

    snprintf(buf, sizeof buf, "TO LEVEL %d", c->level);
    hf_text(ren, g->font, r.x + 14, r.y + 86, buf, hf_with_alpha(HF_WHITE_F, 0.7f));

    // A row of pips so the current progression is readable at a glance. How many
    // there are is the subject's own ceiling — eight for a gun, three for an
    // elemental mod, the passive's own maximum — and it used to be eight for
    // everything, which drew a mod as a gun that was barely started.
    for (int p = 0; p < hf_card_max_level(c); p++) {
      const bool on = p < c->level;
      const float px = r.x + 14 + (float)p * 13.0f;
      hf_fill_rect(ren, (SDL_FRect){px, r.y + 100, 9, 6}, on ? accent : hf_rgba(60, 66, 80, 160));
    }

    hf_text(ren, g->font, r.x + 14, r.y + 122, desc, hf_with_alpha(HF_WHITE_F, 0.55f));

    snprintf(buf, sizeof buf, "[ %d ]", i + 1);
    hf_text_center(ren, g->font_big, r.x + r.w * 0.5f, r.y + r.h - 34.0f, buf, accent);
  }

  hf_text_center(ren, g->font, (float)W * 0.5f, y0 + card_h + 24.0f, "PRESS 1, 2 OR 3", hf_with_alpha(HF_AMBER_F, 0.6f));
}

// The title card for a new level.
//
// Two levels is a small structural fact about the run and an enormous
// experiential one, so the break gets announced: the screen goes dark, the
// level says its name, and the second one says a different kind of name.
static void draw_level_banner(hf_gfx *g, const hf_battle *b) {
  if (b->level_banner <= 0.0f || !b->level_def) return;
  SDL_Renderer *ren = g->ren;
  const int W = g->w, H = g->h;
  const float t = b->level_banner;

  // Fades in fast and out slow, so it is readable for most of its life.
  const float a = t > 0.75f ? (1.0f - t) * 4.0f : fminf(1.0f, t * 2.6f);

  hf_blend(ren, SDL_BLENDMODE_BLEND);
  hf_fill_rect(ren, (SDL_FRect){0, 0, (float)W, (float)H}, hf_rgba(3, 4, 9, (int)(180.0f * a)));

  const bool organic = b->organic_level;
  const SDL_FColor col = organic ? hf_rgba(208, 92, 96, (int)(255.0f * a)) : hf_with_alpha(HF_AMBER_F, a);

  hf_text_center(ren, g->font_big, (float)W * 0.5f, (float)H * 0.40f, b->level_def->name, col);
  hf_text_center(ren, g->font, (float)W * 0.5f, (float)H * 0.40f + 28.0f, b->level_def->subtitle,
                 hf_with_alpha(HF_WHITE_F, 0.75f * a));
  hf_blend(ren, SDL_BLENDMODE_BLEND);

  hf_text_center(ren, g->font, (float)W * 0.5f, (float)H * 0.40f + 52.0f,
                 organic ? "NOTHING YOU KNOW ABOUT ARMOUR APPLIES HERE" : "THREE WARLORDS HOLD THIS GROUND",
                 hf_with_alpha(HF_WHITE_F, 0.45f * a));
}

// A short flare when the player's hull grows a class. The ship has just been
// replaced by a different object, and without a cue it reads as a glitch.
static void draw_growth_flash(hf_gfx *g, const hf_battle *b, const hf_view *v) {
  if (b->growth_flash <= 0.0f) return;
  float sx, sy;
  view_project(v, b->player.x, b->player.y, &sx, &sy);
  const float t = b->growth_flash;
  hf_blend(g->ren, SDL_BLENDMODE_ADD);
  ring_outline(g->ren, sx, sy, (1.0f - t) * 260.0f * v->zoom + 30.0f, 30,
               hf_rgba(255, 226, 170, (int)(190.0f * t)), 2.0f);
  hf_blend(g->ren, SDL_BLENDMODE_BLEND);
}

static void render_battle_hud(hf_gfx *g, const hf_battle *b) {
  SDL_Renderer *ren = g->ren;
  const int W = g->w, H = g->h;
  char buf[160];

  // ── top-left: the run
  {
    const SDL_FRect r = {16, 16, 300, 62};
    hf_panel(ren, r, hf_rgba(6, 9, 18, 205), HF_AMBER_DIM_F);
    hf_text(ren, g->font_big, r.x + 10, r.y + 7, "HULKFALL", HF_AMBER_F);

    const int mins = (int)(b->run_time / 60.0f);
    const float secs = b->run_time - (float)mins * 60.0f;
    snprintf(buf, sizeof buf, "T %02d:%04.1f", mins, secs);
    hf_text(ren, g->font, r.x + 10, r.y + 28, buf, hf_with_alpha(HF_WHITE_F, 0.75f));

    snprintf(buf, sizeof buf, "KILLS %llu", (unsigned long long)b->kills);
    hf_text(ren, g->font, r.x + 10, r.y + 42, buf, HF_AMBER_F);

    // Level and the progress towards the next one, which is the number the
    // player is actually watching.
    snprintf(buf, sizeof buf, "LV %d", b->level);
    hf_text(ren, g->font, r.x + 130, r.y + 42, buf, hf_with_alpha(HF_CYAN_F, 0.95f));
    hf_bar(ren, (SDL_FRect){r.x + 176, r.y + 42, 112, 8}, b->xp / b->xp_next, hf_rgb(150, 210, 255),
           hf_rgba(90, 140, 190, 180));

    snprintf(buf, sizeof buf, "THREATS %d", b->enemies.live);
    hf_text_right(ren, g->font, r.x + r.w - 10, r.y + 28, buf, hf_with_alpha(HF_RED_F, 0.95f));
    // The phase name is the run's only signpost: it tells the player that the
    // game has changed shape, which is otherwise invisible until it hurts.
    hf_text_right(ren, g->font, r.x + r.w - 10, r.y + 42, b->phase_name ? b->phase_name : "",
                  hf_with_alpha(HF_AMBER_F, 0.8f));
  }

  // ── top-right: performance
  {
    const SDL_FRect r = {(float)W - 176, 16, 160, 40};
    hf_panel(ren, r, hf_rgba(6, 9, 18, 205), HF_AMBER_DIM_F);
    if (s_fps > 0.0f) {
      snprintf(buf, sizeof buf, "FPS %5.1f", s_fps);
    } else {
      snprintf(buf, sizeof buf, "FPS  ----");
    }
    hf_text_right(ren, g->font, r.x + r.w - 10, r.y + 9, buf, HF_AMBER_F);
    hf_text(ren, g->font, r.x + 10, r.y + 9, "BOT", hf_with_alpha(HF_WHITE_F, 0.6f));
    hf_text(ren, g->font, r.x + 10, r.y + 21, b->bot ? b->bot : "-", hf_with_alpha(HF_CYAN_F, 0.8f));
  }

  // ── bottom-left: the player's durability
  {
    const SDL_FRect r = {16, (float)H - 116, 300, 100};
    hf_panel(ren, r, hf_rgba(6, 9, 18, 212), HF_AMBER_DIM_F);
    const float x = r.x + 12, wdt = r.w - 24;
    const hf_ship *p = &b->player;

    // The shield row carries its state, not just its level: a bar that is
    // refilling and a bar that is frozen look identical, and the difference is
    // whether it is safe to re-engage.
    snprintf(buf, sizeof buf, "%3.0f", p->shield);
    stat_row(g, x, r.y + 12, wdt, "SHD", buf, p->shield / p->shield_max, HF_CYAN_F);
    // The shield row carries its state, not just its level: a bar that is
    // refilling and a bar that is frozen look identical, and the difference is
    // whether it is safe to re-engage.
    {
      const char *st = "UP";
      SDL_FColor sc = hf_with_alpha(HF_CYAN_F, 0.8f);
      switch (p->shield_state) {
        case HF_SHIELD_STRESSED: st = "SETTLING"; sc = hf_with_alpha(HF_AMBER_F, 0.85f); break;
        case HF_SHIELD_BROKEN: st = "DOWN"; sc = hf_with_alpha(HF_RED_F, 0.95f); break;
        case HF_SHIELD_RISING: st = "RISING"; sc = hf_with_alpha(HF_GREEN_F, 0.9f); break;
        default: break;
      }
      hf_text(ren, g->font, x, r.y + 92, st, sc);
    }
    {
      const char *st = "UP";
      SDL_FColor sc = hf_with_alpha(HF_CYAN_F, 0.8f);
      switch (p->shield_state) {
        case HF_SHIELD_STRESSED: st = "SETTLING"; sc = hf_with_alpha(HF_AMBER_F, 0.85f); break;
        case HF_SHIELD_BROKEN: st = "DOWN"; sc = hf_with_alpha(HF_RED_F, 0.95f); break;
        case HF_SHIELD_RISING: st = "RISING"; sc = hf_with_alpha(HF_GREEN_F, 0.9f); break;
        default: break;
      }
      hf_text(ren, g->font, x, r.y + 92, st, sc);
    }
    snprintf(buf, sizeof buf, "%3.0f", p->armor);
    stat_row(g, x, r.y + 28, wdt, "ARM", buf, p->armor / p->armor_max, HF_AMBER_F);
    snprintf(buf, sizeof buf, "%3.0f", (float)p->n_alive);
    stat_row(g, x, r.y + 44, wdt, "MOD", buf, hf_ship_hull_fraction(p), HF_GREEN_F);

    hf_text(ren, g->font, x, r.y + 66, "HULL SECTIONS REMAINING", hf_with_alpha(HF_WHITE_F, 0.4f));

    const float bx = x, bw = wdt;
    hf_bar(ren, (SDL_FRect){bx, r.y + 78, bw, 8}, hf_ship_hull_fraction(p),
           hf_shade(HF_GREEN_F, 1.0f), hf_rgba(70, 130, 90, 180));
  }

  // ── bottom-right: the guns, with their cooldowns
  {
    const float row_h = 17.0f;
    const float h = row_h * (float)b->n_weapons + 26.0f;
    const SDL_FRect r = {(float)W - 246, (float)H - h - 16, 230, h};
    hf_panel(ren, r, hf_rgba(6, 9, 18, 212), HF_AMBER_DIM_F);
    hf_text(ren, g->font, r.x + 10, r.y + 8, "WEAPONS  AUTO-FIRE", hf_with_alpha(HF_WHITE_F, 0.5f));

    for (int i = 0; i < b->n_weapons; i++) {
      const hf_weapon *w = &b->weapons[i];
      const hf_weapon_def *d = &HF_WEAPONS[w->id];
      const float y = r.y + 22.0f + row_h * (float)i;

      // Ready when the bar is full. A cooling gun dims, which is the only
      // feedback the player gets that a weapon is doing anything.
      const float ready = 1.0f - w->cd / hf_weapon_cooldown(w);
      const bool hot = w->cd <= 0.0f;
      const SDL_FColor tint = hot ? HF_AMBER_F : hf_shade(HF_AMBER_F, 0.55f);

      hf_text(ren, g->font, r.x + 10, y, d->short_name, tint);
      snprintf(buf, sizeof buf, "LV%d", w->level);
      hf_text(ren, g->font, r.x + 40, y, buf, hf_with_alpha(HF_WHITE_F, hot ? 0.75f : 0.35f));
      hf_bar(ren, (SDL_FRect){r.x + 76, y - 1, 140, 8}, ready, hot ? HF_AMBER_F : HF_AMBER_DIM_F,
             hf_rgba(120, 90, 40, 170));
    }
  }

  hf_text_center(ren, g->font, (float)W * 0.5f, (float)H - 26,
                 "WASD THRUST    GUNS FIRE THEMSELVES    R RELOAD SEED    ESC QUIT",
                 hf_with_alpha(HF_AMBER_F, 0.45f));
}

static void draw_run_summary(hf_gfx *g, const hf_battle *b, const hf_meta *meta, uint64_t earned);

void hf_render_battle(hf_gfx *g, const hf_battle *b, const hf_meta *meta, uint64_t earned) {
  SDL_Renderer *ren = g->ren;

  hf_gfx_begin(g, hf_rgb(5, 6, 12));
  // Everything from here to the matching scene_end is the world, and the world
  // glows. The interface below is drawn afterwards, on top, and does not.
  hf_gfx_scene_begin(g);
  render_sky(g, b->cam_x, b->cam_y, b->seed, b->run_time);

  hf_rng shake_rng;
  hf_rng_seed(&shake_rng, b->seed ^ (b->tick * 2654435761u), 0x8a77);
  const float amp = b->shake * 9.0f;

  hf_view v = {
      .cam_x = b->cam_x,
      .cam_y = b->cam_y,
      .zoom = b->zoom,
      .ox = (float)g->w * 0.5f,
      .oy = (float)g->h * 0.5f,
      .shake_x = hf_rng_spread(&shake_rng, amp),
      .shake_y = hf_rng_spread(&shake_rng, amp),
  };

  for (int i = 0; i < HF_ENEMY_MAX; i++) {
    const hf_enemy *e = &b->enemies.items[i];
    if (!e->alive || e->ship.destroyed) continue;
    const float thrust = 0.45f + 0.35f * (1.0f - e->spawn_anim);
    draw_ship_instance(g, &e->ship, &v, thrust);
  }

  draw_debris(g, &b->debris, &v);
  draw_projectiles(g, &b->shots, &v);

  if (!b->player.destroyed) {
    // The marker goes under the hull, so it cannot cover the ship it is
    // describing. The shield is not drawn here at all any more: it is drawn in
    // one pass over the whole field after every hull, because a flash at the
    // point a round stopped has to be over the ship it stopped on.
    draw_player_marker(g, b, &v);
    // The player's plume follows the actual thrust, so the ship visibly
    // accelerates rather than merely moving.
    const float thrust = 0.35f + 0.65f * fminf(1.0f, sqrtf(b->player.vx * b->player.vx + b->player.vy * b->player.vy) /
                                                        220.0f);
    draw_ship_instance(g, &b->player, &v, thrust);
  }

  draw_muzzle_flashes(g, b, &v);
  draw_loot(g, b, &v);
  draw_chests(g, b, &v);
  draw_strike_craft(g, b, &v);
  draw_drones_and_shotfx(g, b, &v);
  draw_fx(g, &b->fx, &v);
  draw_threat_markers(g, b, &v);
  draw_shield_flashes(g, b, &v);
  draw_target_bracket(g, b, &v);

  if (b->flash > 0.0f) {
    hf_blend(ren, SDL_BLENDMODE_ADD);
    hf_fill_rect(ren, (SDL_FRect){0, 0, (float)g->w, (float)g->h}, hf_rgba(255, 140, 130, (int)(b->flash * 60.0f)));
    hf_blend(ren, SDL_BLENDMODE_BLEND);
  }

  hf_gfx_scene_end(g);

  render_battle_hud(g, b);
  draw_boss_indicator(g, b, &v);
  draw_growth_flash(g, b, &v);
  if (b->choosing) draw_card_screen(g, b);
  if (b->opening) draw_chest_screen(g, b);
  draw_level_banner(g, b);
  if (b->outcome != HF_RUN_ACTIVE) draw_run_summary(g, b, meta, earned);
  hf_gfx_end(g);
}

// ── the ends of a run, and the space between them ────────────────────────────

// The summary.
//
// Everything the run did, in the order a player cares about it: how it ended,
// how long it lasted, what it killed, what it built, and what it was worth.
// The last line is the one that matters for a roguelite, because it is the
// reason to press the key.
static void draw_run_summary(hf_gfx *g, const hf_battle *b, const hf_meta *meta, uint64_t earned) {
  SDL_Renderer *ren = g->ren;
  const int W = g->w, H = g->h;
  const bool won = b->outcome == HF_RUN_WON;
  char buf[160];

  const float fade = b->outcome_fade;
  hf_blend(ren, SDL_BLENDMODE_BLEND);
  hf_fill_rect(ren, (SDL_FRect){0, 0, (float)W, (float)H}, hf_rgba(4, 6, 12, (int)(215.0f * fade)));

  const SDL_FColor title_col = won ? HF_GREEN_F : HF_RED_F;
  snprintf(buf, sizeof buf, "%s", won ? "RUN COMPLETE" : "SHIP DESTROYED");
  hf_text_center(ren, g->font_big, (float)W * 0.5f, (float)H * 0.13f, buf, title_col);

  const float w = fminf((float)W * 0.62f, 720.0f);
  const float x = ((float)W - w) * 0.5f;
  float y = (float)H * 0.22f;
  const SDL_FRect panel = {x, y, w, 330.0f};
  hf_panel(ren, panel, hf_rgba(8, 11, 20, 235), HF_AMBER_DIM_F);

  y += 16.0f;
  #define ROW(label, value)                                                                    \
    do {                                                                                       \
      hf_text(ren, g->font, x + 20, y, label, hf_with_alpha(HF_WHITE_F, 0.55f));               \
      hf_text_right(ren, g->font, x + w - 20, y, value, HF_WHITE_F);                           \
      y += 16.0f;                                                                              \
    } while (0)

  {
    const int mins = (int)(b->survived_time / 60.0f);
    const float secs = b->survived_time - (float)mins * 60.0f;
    snprintf(buf, sizeof buf, "%02d:%04.1f", mins, secs);
    ROW("SURVIVED", buf);
  }
  snprintf(buf, sizeof buf, "%llu", (unsigned long long)b->kills);
  ROW("KILLS", buf);
  snprintf(buf, sizeof buf, "%d", b->level);
  ROW("LEVEL REACHED", buf);
  snprintf(buf, sizeof buf, "%llu", (unsigned long long)b->mods_destroyed);
  ROW("MODULES DESTROYED", buf);
  snprintf(buf, sizeof buf, "%llu", (unsigned long long)b->chunks_detached);
  ROW("SECTIONS TORN OFF", buf);
  snprintf(buf, sizeof buf, "%s", hf_player_ship_at(b->ship_index)->name);
  ROW("HULL", buf);

  y += 6.0f;
  hf_text(ren, g->font, x + 20, y, "FIT", hf_with_alpha(HF_WHITE_F, 0.55f));
  y += 16.0f;
  for (int i = 0; i < b->n_weapons; i++) {
    const hf_weapon *wp = &b->weapons[i];
    snprintf(buf, sizeof buf, "%s  LV%d", HF_WEAPONS[wp->id].name, wp->level);
    hf_text(ren, g->font, x + 32, y, buf, hf_with_alpha(HF_AMBER_F, 0.9f));
    y += 14.0f;
  }
  for (int i = 0; i < HF_PAS_COUNT; i++) {
    if (b->passives[i] == 0) continue;
    snprintf(buf, sizeof buf, "%s  x%d", HF_PASSIVES[i].name, b->passives[i]);
    hf_text(ren, g->font, x + 32, y, buf, hf_with_alpha(hf_rgb(HF_PASSIVES[i].rgb[0], HF_PASSIVES[i].rgb[1],
                                                              HF_PASSIVES[i].rgb[2]),
                                                        0.9f));
    y += 14.0f;
  }
  #undef ROW

  // The reward, and the total it lands in. This is the line that makes the next
  // run a decision rather than a repeat.
  const float ry = panel.y + panel.h + 22.0f;
  snprintf(buf, sizeof buf, "SALVAGE BANKED  +%llu", (unsigned long long)earned);
  hf_text_center(ren, g->font_big, (float)W * 0.5f, ry, buf, HF_GREEN_F);
  if (meta) {
    snprintf(buf, sizeof buf, "CARRIER HOLDS %llu    RUNS %u    WINS %u", (unsigned long long)meta->scrap,
             meta->runs, meta->wins);
    hf_text_center(ren, g->font, (float)W * 0.5f, ry + 26.0f, buf, hf_with_alpha(HF_WHITE_F, 0.6f));
  }

  if (b->outcome_banked) {
    hf_text_center(ren, g->font, (float)W * 0.5f, ry + 54.0f, "R  FLY AGAIN       H  HANGAR       ESC  QUIT",
                   hf_with_alpha(HF_AMBER_F, 0.8f));
  } else {
    hf_text_center(ren, g->font, (float)W * 0.5f, ry + 54.0f, "TALLYING...", hf_with_alpha(HF_WHITE_F, 0.5f));
  }
}

// The application icon, drawn with the game's own hull generator. An icon that
// is a render of the actual ship, from the actual code, cannot drift away from
// what the game looks like.
void hf_render_icon(hf_gfx *g, uint64_t seed) {
  SDL_Renderer *ren = g->ren;
  const float S = (float)g->w;
  hf_gfx_begin(g, hf_rgb(10, 12, 20));

  // A subtle vertical wash, so the icon is not a flat rectangle in a launcher.
  hf_blend(ren, SDL_BLENDMODE_NONE);
  hf_grad_rect(ren, (SDL_FRect){0, 0, S, S}, hf_rgb(20, 26, 40), hf_rgb(20, 26, 40), hf_rgb(8, 10, 16),
              hf_rgb(8, 10, 16));
  hf_blend(ren, SDL_BLENDMODE_ADD);
  hf_blob(ren, S * 0.5f, S * 0.42f, S * 0.46f, hf_rgba(60, 90, 150, 90), hf_rgba(0, 0, 0, 0), 24);
  hf_blend(ren, SDL_BLENDMODE_BLEND);

  hf_rng rng;
  hf_rng_seed(&rng, seed, 0x1c0a);
  hf_ship_design d;
  if (!hf_ship_generate(&d, ren, &rng, HF_FACTION_HEGEMONY, HF_SIZE_CRUISER)) {
    hf_gfx_end(g);
    return;
  }

  // Fit the hull to the icon with a little margin, then light it from behind.
  const float fit = S * 0.78f;
  const float ws = fit / (float)d.sprite_h;
  hf_blend(ren, SDL_BLENDMODE_ADD);
  for (int i = 0; i < d.n_mods; i++) {
    const hf_module *m = &d.mods[i];
    if (m->kind != HF_CELL_ENGINE) continue;
    float ox, oy;
    rot_pt(m->wx, m->wy + d.cell * 0.5f, 0.0f, &ox, &oy);
    const float ex = S * 0.5f + ox * ws, ey = S * 0.5f + oy * ws;
    hf_plume(ren, ex, ey, 0.0f, 1.0f, d.cell * 3.4f * ws, d.cell * 0.5f * ws, hf_rgba(255, 150, 50, 170), 14);
  }
  hf_blend(ren, SDL_BLENDMODE_BLEND);

  hf_sprite_draw(ren, d.sprite, S * 0.5f, S * 0.5f, 0.0f, ws, HF_WHITE_F);
  hf_ship_design_free(&d);

  hf_gfx_end(g);
}
