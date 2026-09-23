// paint.c — see paint.h for what this is and why it exists.
#include "game/paint.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

// ── canvas ───────────────────────────────────────────────────────────────────

bool hf_cv_init(hf_canvas *c, int w, int h) {
  if (!c || w <= 0 || h <= 0) return false;
  memset(c, 0, sizeof *c);
  const size_t n = (size_t)w * (size_t)h;
  c->albedo = calloc(n * 3, sizeof(float));
  c->height = calloc(n, sizeof(float));
  c->glow = calloc(n * 3, sizeof(float));
  c->cov = calloc(n, sizeof(float));
  if (!c->albedo || !c->height || !c->glow || !c->cov) {
    hf_cv_free(c);
    return false;
  }
  c->w = w;
  c->h = h;
  // The painter's own stream. Seeded from the design, never from the battle:
  // art must not be able to move the simulation, and this is the same rule the
  // bake's hf_rng already follows.
  c->rng = 0x9e3779b9u;
  return true;
}

void hf_cv_free(hf_canvas *c) {
  if (!c) return;
  free(c->albedo);
  free(c->height);
  free(c->glow);
  free(c->cov);
  memset(c, 0, sizeof *c);
}

float hf_cv_rand(hf_canvas *c) {
  uint32_t x = c->rng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  c->rng = x;
  return (float)(x >> 8) * (1.0f / 16777216.0f);
}

float hf_cv_range(hf_canvas *c, float lo, float hi) { return lo + (hi - lo) * hf_cv_rand(c); }

// ── stamping ─────────────────────────────────────────────────────────────────

// A cheap per-pixel hash, so grain is a texture rather than a flat tint.
static inline float hash2(int x, int y) {
  uint32_t h = (uint32_t)x * 0x27d4eb2du ^ (uint32_t)y * 0x165667b1u;
  h ^= h >> 15;
  h *= 0x2545f491u;
  h ^= h >> 13;
  return (float)(h & 0xffff) * (1.0f / 65536.0f);
}

// One pixel of one shape. `cov` is the shape's coverage, `sd` its signed
// distance in canvas pixels (positive inside), which is what rolls the edge:
// the lift ramps up over `bevel` pixels instead of stepping, and the lighting
// pass reads that ramp as a bevel without being told it is one.
static inline void stamp(hf_canvas *c, int x, int y, float cov, float sd, const hf_mat *m, float tone) {
  if (cov <= 0.0f) return;
  const size_t i = (size_t)y * (size_t)c->w + (size_t)x;
  float a = cov * (m->opacity > 0.0f ? m->opacity : 1.0f);
  float t = 1.0f;
  if (m->bevel > 0.0f) {
    t = 0.5f + sd / m->bevel;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
  }
  const float lift = m->lift * t;
  float g = 1.0f;
  if (m->grain > 0.0f) g = tone * (1.0f + 0.018f * m->grain * (hash2(x, y) - 0.5f));

  float *al = c->albedo + i * 3;
  al[0] += (m->r * g - al[0]) * a;
  al[1] += (m->g * g - al[1]) * a;
  al[2] += (m->b * g - al[2]) * a;

  float *gl = c->glow + i * 3;
  gl[0] += (m->r * g * m->glow - gl[0]) * a;
  gl[1] += (m->g * g * m->glow - gl[1]) * a;
  gl[2] += (m->b * g * m->glow - gl[2]) * a;

  c->height[i] += lift * a;
  if (a > c->cov[i]) c->cov[i] = a;
}

// The bounding box of a shape, clipped to the canvas, as integers. Every
// primitive walks its own box, so an empty canvas corner costs nothing.
static bool clip_box(const hf_canvas *c, float x0, float y0, float x1, float y1, int *ix0, int *iy0, int *ix1,
                     int *iy1) {
  int a = (int)floorf(x0), b = (int)floorf(y0), d = (int)ceilf(x1), e = (int)ceilf(y1);
  if (a < 0) a = 0;
  if (b < 0) b = 0;
  if (d > c->w - 1) d = c->w - 1;
  if (e > c->h - 1) e = c->h - 1;
  if (a > d || b > e) return false;
  *ix0 = a;
  *iy0 = b;
  *ix1 = d;
  *iy1 = e;
  return true;
}

// Coverage and distance for a pixel `r` away from a boundary, in canvas pixels.
static inline float cover(float sd) {
  float v = 0.5f + sd;
  return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

void hf_cv_capsule(hf_canvas *c, float x0, float y0, float x1, float y1, float r, const hf_mat *m) {
  int ix0, iy0, ix1, iy1;
  if (!clip_box(c, fminf(x0, x1) - r - 2, fminf(y0, y1) - r - 2, fmaxf(x0, x1) + r + 2, fmaxf(y0, y1) + r + 2, &ix0,
                &iy0, &ix1, &iy1))
    return;
  const float dx = x1 - x0, dy = y1 - y0;
  const float len2 = dx * dx + dy * dy;
  const float tone = 1.0f + m->grain * (hf_cv_rand(c) - 0.5f) * 0.35f;
  for (int y = iy0; y <= iy1; y++) {
    for (int x = ix0; x <= ix1; x++) {
      const float px = (float)x + 0.5f - x0, py = (float)y + 0.5f - y0;
      float t = len2 > 0.0f ? (px * dx + py * dy) / len2 : 0.0f;
      t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
      const float qx = px - dx * t, qy = py - dy * t;
      const float sd = r - sqrtf(qx * qx + qy * qy);
      stamp(c, x, y, cover(sd), sd, m, tone);
    }
  }
}

void hf_cv_ellipse(hf_canvas *c, float cx, float cy, float rx, float ry, const hf_mat *m) {
  if (rx <= 0.0f || ry <= 0.0f) return;
  int ix0, iy0, ix1, iy1;
  if (!clip_box(c, cx - rx - 2, cy - ry - 2, cx + rx + 2, cy + ry + 2, &ix0, &iy0, &ix1, &iy1)) return;
  const float tone = 1.0f + m->grain * (hf_cv_rand(c) - 0.5f) * 0.35f;
  // An ellipse has no closed-form distance, so the gradient is normalised: the
  // first-order approximation is exact on the axes and never off by more than a
  // fraction of a pixel at the diagonals, which is smaller than the bevel.
  const float kx = 1.0f / (rx * rx), ky = 1.0f / (ry * ry);
  for (int y = iy0; y <= iy1; y++) {
    const float py = (float)y + 0.5f - cy;
    for (int x = ix0; x <= ix1; x++) {
      const float px = (float)x + 0.5f - cx;
      const float f = px * px * kx + py * py * ky;
      const float gx = 2.0f * px * kx, gy = 2.0f * py * ky;
      const float gl = sqrtf(gx * gx + gy * gy);
      const float sd = gl > 1e-6f ? (1.0f - sqrtf(f)) / gl : 1.0f;
      stamp(c, x, y, cover(sd), sd, m, tone);
    }
  }
}

void hf_cv_box(hf_canvas *c, float cx, float cy, float hw, float hh, float round, const hf_mat *m) {
  if (hw <= 0.0f || hh <= 0.0f) return;
  int ix0, iy0, ix1, iy1;
  if (!clip_box(c, cx - hw - 2, cy - hh - 2, cx + hw + 2, cy + hh + 2, &ix0, &iy0, &ix1, &iy1)) return;
  const float tone = 1.0f + m->grain * (hf_cv_rand(c) - 0.5f) * 0.35f;
  const float r = round < 0.0f ? 0.0f : round;
  for (int y = iy0; y <= iy1; y++) {
    const float py = (float)y + 0.5f - cy;
    for (int x = ix0; x <= ix1; x++) {
      const float px = (float)x + 0.5f - cx;
      const float qx = fabsf(px) - (hw - r), qy = fabsf(py) - (hh - r);
      const float mx = qx > 0.0f ? qx : 0.0f, my = qy > 0.0f ? qy : 0.0f;
      const float inner = sqrtf(mx * mx + my * my) - r;
      float sd;
      if (inner > 0.0f) {
        sd = -inner;
      } else {
        const float ox = qx > qy ? qx : qy;
        sd = -(ox < 0.0f ? ox : 0.0f);
      }
      stamp(c, x, y, cover(sd), sd, m, tone);
    }
  }
}

void hf_cv_arc(hf_canvas *c, float cx, float cy, float r0, float r1, float a0, float a1, const hf_mat *m) {
  if (r1 <= r0) return;
  int ix0, iy0, ix1, iy1;
  if (!clip_box(c, cx - r1 - 2, cy - r1 - 2, cx + r1 + 2, cy + r1 + 2, &ix0, &iy0, &ix1, &iy1)) return;
  const float tone = 1.0f + m->grain * (hf_cv_rand(c) - 0.5f) * 0.35f;
  const float mid = (r0 + r1) * 0.5f, half = (r1 - r0) * 0.5f;
  for (int y = iy0; y <= iy1; y++) {
    const float py = (float)y + 0.5f - cy;
    for (int x = ix0; x <= ix1; x++) {
      const float px = (float)x + 0.5f - cx;
      float ang = atan2f(py, px);
      if (ang < 0.0f) ang += 6.28318530718f;
      float d = mid - sqrtf(px * px + py * py); // radial distance to the ring's mid-line
      if (d < 0.0f) d = -d;
      const float sd = half - d;
      if (ang < a0 || ang > a1) continue;
      stamp(c, x, y, cover(sd), sd, m, tone);
    }
  }
}

void hf_cv_groove(hf_canvas *c, float x0, float y0, float x1, float y1, float width, float depth) {
  hf_mat m = {0};
  m.lift = -depth;
  m.bevel = width;
  hf_cv_capsule(c, x0, y0, x1, y1, width * 0.5f, &m);
}

void hf_cv_poly(hf_canvas *c, const float *xy, int n, const hf_mat *m) {
  if (n < 3) return;
  float bx0 = xy[0], by0 = xy[1], bx1 = xy[0], by1 = xy[1];
  for (int i = 1; i < n; i++) {
    const float x = xy[i * 2], y = xy[i * 2 + 1];
    if (x < bx0) bx0 = x;
    if (y < by0) by0 = y;
    if (x > bx1) bx1 = x;
    if (y > by1) by1 = y;
  }
  int ix0, iy0, ix1, iy1;
  if (!clip_box(c, bx0 - 2, by0 - 2, bx1 + 2, by1 + 2, &ix0, &iy0, &ix1, &iy1)) return;

  const float tone = 1.0f + m->grain * (hf_cv_rand(c) - 0.5f) * 0.35f;
  // Distance is only interesting near the boundary — it rolls the edge there —
  // and everything deeper in is at full coverage whatever the exact number is.
  // So the row's crossings give a cheap lower bound, and the honest distance is
  // computed for the band where it can still change the result. Without this the
  // silhouette of a capital costs sixty edges for each of a million pixels.
  const float band = m->bevel + 2.0f;
  float *xs = malloc((size_t)n * sizeof(float));
  if (!xs) return;
  // A row can cross a simple polygon at most n times, and each crossing is
  // stored as an x,y pair: n crossings of capacity, not n floats.
  float *prev = malloc((size_t)n * 2 * sizeof(float));
  float *next = malloc((size_t)n * 2 * sizeof(float));
  int n_prev = 0, n_next = 0, row_prev = -99, row_next = -99;
  if (!prev || !next) {
    free(xs);
    free(prev);
    free(next);
    return;
  }

  for (int y = iy0; y <= iy1; y++) {
    const float sy = (float)y + 0.5f;
    int nx = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) {
      const float ay = xy[j * 2 + 1], by = xy[i * 2 + 1];
      if ((ay <= sy && by > sy) || (by <= sy && ay > sy)) {
        const float ax = xy[j * 2], bxx = xy[i * 2];
        if (nx < n) xs[nx++] = ax + (sy - ay) / (by - ay) * (bxx - ax);
      }
    }
    // Keep a small window of neighbouring rows' crossings so that a boundary
    // running across the rows — a bow, a stern — is measured in two dimensions
    // rather than only along the scanline.
    if (y - 2 == row_prev) { // shift the window along
      float *tmp = prev;
      prev = next;
      next = tmp;
      n_prev = n_next;
      row_prev = row_next;
    } else if (y - 2 > row_prev) {
      n_prev = 0;
      row_prev = y - 2;
      if (row_prev >= iy0) {
        const float wy = (float)row_prev + 0.5f;
        for (int i = 0, j = n - 1; i < n && n_prev < n; j = i++) {
          const float ay = xy[j * 2 + 1], by = xy[i * 2 + 1];
          if ((ay <= wy && by > wy) || (by <= wy && ay > wy)) {
            const float ax = xy[j * 2], bxx = xy[i * 2];
            prev[n_prev * 2] = ax + (wy - ay) / (by - ay) * (bxx - ax);
            prev[n_prev * 2 + 1] = wy;
            n_prev++;
          }
        }
      }
    }
    n_next = 0;
    row_next = y + 2;
    if (row_next <= iy1) {
      const float wy = (float)row_next + 0.5f;
      for (int i = 0, j = n - 1; i < n && n_next < n; j = i++) {
        const float ay = xy[j * 2 + 1], by = xy[i * 2 + 1];
        if ((ay <= wy && by > wy) || (by <= wy && ay > wy)) {
          const float ax = xy[j * 2], bxx = xy[i * 2];
          next[n_next * 2] = ax + (wy - ay) / (by - ay) * (bxx - ax);
          next[n_next * 2 + 1] = wy;
          n_next++;
        }
      }
    }
    if (nx < 2) continue;

    for (int x = ix0; x <= ix1; x++) {
      const float sx = (float)x + 0.5f;
      bool inside = false;
      float near_x = 1e9f;
      for (int i = 0; i < nx; i++) {
        if (xs[i] < sx) inside = !inside;
        const float d = fabsf(sx - xs[i]);
        if (d < near_x) near_x = d;
      }
      if (!inside && near_x > 1.5f) continue;
      float sd;
      if (near_x > band) {
        sd = inside ? band + 1.0f : -band - 1.0f;
      } else {
        float best = near_x * near_x;
        for (int i = 0; i < n_prev; i++) {
          const float dx = sx - prev[i * 2], dy = sy - prev[i * 2 + 1];
          const float d2 = dx * dx + dy * dy;
          if (d2 < best) best = d2;
        }
        for (int i = 0; i < n_next; i++) {
          const float dx = sx - next[i * 2], dy = sy - next[i * 2 + 1];
          const float d2 = dx * dx + dy * dy;
          if (d2 < best) best = d2;
        }
        const float d = sqrtf(best);
        sd = inside ? d : -d;
      }
      stamp(c, x, y, cover(sd), sd, m, tone);
    }
  }
  free(xs);
  free(prev);
  free(next);
}

// ── resolve ──────────────────────────────────────────────────────────────────

// A box blur with a running sum: two passes, constant cost per pixel whatever
// the radius. Used for the occlusion scales and for the convexity highlight.
static void box_blur(const float *src, float *dst, float *tmp, int w, int h, int r) {
  const float inv = 1.0f / (float)(2 * r + 1);
  for (int y = 0; y < h; y++) {
    const float *s = src + (size_t)y * (size_t)w;
    float *d = tmp + (size_t)y * (size_t)w;
    float sum = 0.0f;
    for (int i = -r; i <= r; i++) sum += s[i < 0 ? 0 : (i >= w ? w - 1 : i)];
    for (int x = 0; x < w; x++) {
      d[x] = sum * inv;
      const int add = x + r + 1, sub = x - r;
      sum += s[add >= w ? w - 1 : add] - s[sub < 0 ? 0 : sub];
    }
  }
  for (int x = 0; x < w; x++) {
    float sum = 0.0f;
    for (int i = -r; i <= r; i++) sum += tmp[(size_t)(i < 0 ? 0 : (i >= h ? h - 1 : i)) * (size_t)w + (size_t)x];
    for (int y = 0; y < h; y++) {
      dst[(size_t)y * (size_t)w + (size_t)x] = sum * inv;
      const int add = y + r + 1, sub = y - r;
      sum += tmp[(size_t)(add >= h ? h - 1 : add) * (size_t)w + (size_t)x] -
             tmp[(size_t)(sub < 0 ? 0 : sub) * (size_t)w + (size_t)x];
    }
  }
}

void hf_cv_resolve(const hf_canvas *c, int ss, uint8_t *out, int *out_w, int *out_h) {
  if (!c->w || !c->h || ss < 1) return;
  const int W = c->w, H = c->h;
  const size_t n = (size_t)W * (size_t)H;
  const int ow = W / ss, oh = H / ss;
  if (out_w) *out_w = ow;
  if (out_h) *out_h = oh;
  if (!out) return;

  float *blur[3] = {NULL, NULL, NULL};
  float *tmp = malloc(n * sizeof(float));
  float *acc = malloc((size_t)ow * (size_t)oh * 4 * sizeof(float));
  if (!tmp || !acc) {
    free(tmp);
    free(acc);
    return;
  }
  memset(acc, 0, (size_t)ow * (size_t)oh * 4 * sizeof(float));

  // Three scales of occlusion: the first is a groove, the last is the shadow a
  // whole deck casts on the hull beside it.
  // Tight radii on purpose. Occlusion is the dark line *at* an edge; a wide one
  // is a fog that eats the middle of every plate and turns a hull into a smudge,
  // which is exactly what the first lit version looked like.
  static const int radii[3] = {1, 3, 7};
  static const float weights[3] = {0.46f, 0.26f, 0.16f};
  for (int k = 0; k < 3; k++) {
    blur[k] = malloc(n * sizeof(float));
    if (blur[k]) box_blur(c->height, blur[k], tmp, W, H, radii[k]);
  }

  // The key light: high and to the left, the same direction the old flat-shaded
  // polygons were lit from, so every hull keeps the side of the ship it always
  // had its highlight on.
  const float lx = -0.48f, ly = -0.72f, lz = 0.50f;
  // Halfway between the light and the eye, for the specular term.
  const float hx = lx, hy = ly, hz = lz + 1.0f;
  const float hl = sqrtf(hx * hx + hy * hy + hz * hz);
  const float hnx = hx / hl, hny = hy / hl, hnz = hz / hl;

  for (int y = 0; y < H; y++) {
    for (int x = 0; x < W; x++) {
      const size_t i = (size_t)y * (size_t)W + (size_t)x;
      const float a = c->cov[i];
      if (a <= 0.002f) continue;

      // Normals from the height field. One-sided at the canvas border, where
      // the hull never is.
      const float hl_ = c->height[i];
      const float hxm = c->height[(size_t)y * W + (size_t)(x > 0 ? x - 1 : x)];
      const float hxp = c->height[(size_t)y * W + (size_t)(x < W - 1 ? x + 1 : x)];
      const float hym = c->height[(size_t)(y > 0 ? y - 1 : y) * W + (size_t)x];
      const float hyp = c->height[(size_t)(y < H - 1 ? y + 1 : y) * W + (size_t)x];
      const float gx = (hxp - hxm) * 0.5f, gy = (hyp - hym) * 0.5f;
      float nx = -gx * 1.25f, ny = -gy * 1.25f, nz = 1.0f;
      const float nl = sqrtf(nx * nx + ny * ny + nz * nz);
      nx /= nl;
      ny /= nl;
      nz /= nl;

      float shade = 1.0f;
      for (int k = 0; k < 3; k++) {
        if (!blur[k]) continue;
        const float d = blur[k][i] - hl_;
        if (d > 0.0f) shade -= weights[k] * (d > 1.0f ? 1.0f : d);
      }
      if (shade < 0.25f) shade = 0.25f;

      // Cast shadow: walk away from the light and keep the strongest blocker.
      // This is what puts a dark edge under a raised plate and along the far
      // side of a tower, and it is the single biggest reason the result reads as
      // a solid object rather than as a drawing of one.
      // Only a *step* casts. The hull is a dome several pixels high, and without
      // the threshold the dome shadows its own far side across half the ship: the
      // test is for a lip, not for a slope, so a blocker has to stand a plate's
      // height above the pixel before it counts for anything.
      float shadow = 1.0f;
      const float step_min = 2.5f;
      static const float steps[5] = {4.0f, 7.0f, 11.0f, 17.0f, 26.0f};
      for (int s = 0; s < 5; s++) {
        const int sxp = x + (int)(-lx * steps[s]);
        const int syp = y + (int)(-ly * steps[s]);
        if (sxp < 0 || syp < 0 || sxp >= W || syp >= H) continue;
        const float hb = c->height[(size_t)syp * W + (size_t)sxp] - hl_ - step_min;
        if (hb <= 0.0f) continue;
        const float occ = hb / (steps[s] * 0.45f);
        const float v = occ > 1.0f ? 1.0f : occ;
        const float sh = 1.0f - 0.55f * v;
        if (sh < shadow) shadow = sh;
      }

      const float ndl = nx * lx + ny * ly + nz * lz;
      float diff = 0.5f + 0.5f * ndl; // wrapped: no fully black facet
      diff *= diff;
      const float ndh = nx * hnx + ny * hny + nz * hnz;
      float spec = 0.0f;
      if (ndh > 0.0f) {
        float sp = ndh * ndh;
        sp *= sp; // ^4
        sp *= sp; // ^8
        sp *= sp; // ^16
        spec = sp;
      }
      const float rim = (1.0f - nz) * (1.0f - nz) * 0.20f;
      // Convexity: how far this pixel stands above its own neighbourhood. Plate
      // tops and rivet caps get a lift; grooves get none, since they are below.
      float edge = 0.0f;
      if (blur[0]) {
        const float e = hl_ - blur[0][i];
        if (e > 0.0f) edge = e > 0.7f ? 0.7f : e;
      }

      // Two renderers, one picture, and the numbers have to be chosen together.
      // The C renderer shows this bake as it is; Godot multiplies it by roughly
      // 0.86 on a flat plate and up to 1.2 on a facet facing the sun (see
      // godot/shaders/hull.gdshader, and tools/hull-dump.c which applies the same
      // arithmetic so the artwork can be judged without a window). Baked at full
      // lighting the two summed to polished chrome; baked much below this the
      // game's hulls went to the dark end of the range and the panel work
      // disappeared. This is the middle: a deck around 0.42 of white, sunlit
      // facets near 0.85, crevices dark.
      const float lit = (0.46f + 0.92f * diff) * shade * shadow;
      const float *al = c->albedo + i * 3;
      const float *gl = c->glow + i * 3;
      // A warm key and a cool fill: metal outdoors is never lit by one
      // colour, and the second term is most of what separates a lit facet
      // from a shaded one without making the shaded side black.
      float r = al[0] * lit * 1.02f + spec * 0.70f + rim * 0.14f + edge * 0.20f + gl[0];
      float g = al[1] * lit * 0.98f + spec * 0.70f + rim * 0.18f + edge * 0.20f + gl[1];
      float b = al[2] * lit * 0.93f + spec * 0.72f + rim * 0.26f + edge * 0.19f + gl[2];
      if (r > 1.0f) r = 1.0f;
      if (g > 1.0f) g = 1.0f;
      if (b > 1.0f) b = 1.0f;

      // Box filter, premultiplied: averaging colour that has already been
      // multiplied by its own coverage is the only way an edge does not get the
      // colour of the transparent pixels beside it.
      float *o = acc + ((size_t)(y / ss) * (size_t)ow + (size_t)(x / ss)) * 4;
      o[0] += r * a;
      o[1] += g * a;
      o[2] += b * a;
      o[3] += a;
    }
  }

  const float inv = 1.0f / (float)(ss * ss);
  for (int y = 0; y < oh; y++) {
    for (int x = 0; x < ow; x++) {
      const float *o = acc + ((size_t)y * (size_t)ow + (size_t)x) * 4;
      uint8_t *p = out + ((size_t)y * (size_t)ow + (size_t)x) * 4;
      float a = o[3] * inv;
      if (a <= 0.0009f) {
        p[0] = p[1] = p[2] = p[3] = 0;
        continue;
      }
      const float ia = 1.0f / (a * (float)(ss * ss));
      float r = o[0] * ia, g = o[1] * ia, b = o[2] * ia;
      if (r > 1.0f) r = 1.0f;
      if (g > 1.0f) g = 1.0f;
      if (b > 1.0f) b = 1.0f;
      p[0] = (uint8_t)(r * 255.0f + 0.5f);
      p[1] = (uint8_t)(g * 255.0f + 0.5f);
      p[2] = (uint8_t)(b * 255.0f + 0.5f);
      p[3] = (uint8_t)(a * 255.0f + 0.5f);
    }
  }

  for (int k = 0; k < 3; k++) free(blur[k]);
  free(tmp);
  free(acc);
}
