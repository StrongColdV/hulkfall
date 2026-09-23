// hull_paint.c — the hull, painted as a lit solid rather than as pixels.
//
// Every shape here goes onto an hf_canvas: colour, height and emission, with
// signed-distance edges. Nothing is shaded as it is drawn. `hf_cv_resolve` then
// derives one normal per pixel from the height field, occludes it at three
// scales, marches a shadow along the key light and filters the result down to
// sprite resolution.
//
// The consequence worth stating once: a raised plate needs no highlight drawn
// on it, a groove needs no dark line, and a rivet needs no lit cap. They are
// heights, and the light finds them. That is the whole reason this file can be
// shorter than the pixel-art painter it replaces while looking like a model
// instead of a diagram.
//
// Scale: the canvas is `ss` times the sprite. A sprite pixel is HF_PX_PER_CELL
// over a grid cell, so one cell is 16 sprite pixels — enough for the detail the
// reference art has, and it is the *style* that had to change, not the
// resolution. `ss` exists so the resolved edges are anti-aliased and the
// bevels land between sprite pixels rather than on them.
#include "game/hull_paint.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "game/paint.h"

// ── the shape of the hull ────────────────────────────────────────────────────

// A monotone cubic through the per-row half-widths. Linear interpolation would
// leave a corner at every row, and a row is 16 pixels: the silhouette would be
// a chain of straight facets, which is exactly what the old stepped outline
// looked like. Fritsch–Carlson tangents are used rather than Catmull–Rom
// because they cannot overshoot — an overshoot here is a hull wider than its
// own cells, and the damage model erases pixels by cell.
static void fc_tangents(const float *v, int n, float *m) {
  if (n < 2) {
    if (n == 1) m[0] = 0.0f;
    return;
  }
  for (int i = 0; i < n - 1; i++) m[i] = v[i + 1] - v[i];
  m[n - 1] = m[n - 2];
  float *t = malloc((size_t)n * sizeof(float));
  if (!t) return;
  t[0] = m[0];
  for (int i = 1; i < n - 1; i++) t[i] = 0.5f * (m[i - 1] + m[i]);
  t[n - 1] = m[n - 2];
  for (int i = 0; i < n - 1; i++) {
    if (m[i] == 0.0f) {
      t[i] = t[i + 1] = 0.0f;
      continue;
    }
    const float a = t[i] / m[i], b = t[i + 1] / m[i];
    const float s = a * a + b * b;
    if (s > 9.0f) {
      const float k = 3.0f / sqrtf(s);
      t[i] = k * a * m[i];
      t[i + 1] = k * b * m[i];
    }
  }
  memcpy(m, t, (size_t)n * sizeof(float));
  free(t);
}

static float hermite(const float *v, const float *m, int n, float u) {
  if (n == 1) return v[0];
  if (u <= 0.0f) return v[0];
  if (u >= (float)(n - 1)) return v[n - 1];
  const int i = (int)u;
  const float t = u - (float)i, t2 = t * t, t3 = t2 * t;
  const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
  const float h10 = t3 - 2.0f * t2 + t;
  const float h01 = -2.0f * t3 + 3.0f * t2;
  const float h11 = t3 - t2;
  return h00 * v[i] + h10 * m[i] + h01 * v[i + 1] + h11 * m[i + 1];
}

typedef struct {
  hf_canvas cv;
  const hf_ship_design *d;
  int ss;
  float ppc;    // canvas pixels per grid cell
  float px;     // canvas pixels per sprite pixel
  float mx;     // centre line, canvas x
  float top;    // canvas y of the nose end of the grid
  float *hw;    // smoothed half-width, canvas px, one entry per row
  float *hwt;   // its tangents
  float *hwb;   // the same without the wings
  float *hwbt;
  int gh;
  float col_hull[3], col_plate[3], col_plate2[3], col_dark[3], col_trim[3], col_bone[3], col_hot[3];
  bool flesh;
} hp;

static float hw_at(const hp *p, const float *v, const float *m, float row) {
  // Values are per row centre, so the parameter is shifted before interpolating.
  return hermite(v, m, p->gh, row - 0.5f);
}

// A point on the hull: `row` runs 0..gh nose to tail, `f` runs -1..1 across.
static void at(const hp *p, float row, float f, float *x, float *y) {
  *x = p->mx + f * hw_at(p, p->hw, p->hwt, row);
  *y = p->top + row * p->ppc;
}

static hf_mat mat(const hp *p, const float col[3], float lift, float bevel, float shine, float glow, float grain) {
  hf_mat m;
  m.r = col[0];
  m.g = col[1];
  m.b = col[2];
  m.lift = lift * p->ss;
  m.bevel = bevel * p->ss;
  m.shine = shine;
  m.glow = glow;
  m.grain = grain;
  m.opacity = 1.0f;
  return m;
}

static float tone_of(const hp *p, float amount) {
  hf_canvas *c = (hf_canvas *)&p->cv;
  return 1.0f + (hf_cv_rand(c) - 0.5f) * amount;
}

static void shade3(const float in[3], float k, float out[3]) {
  out[0] = in[0] * k;
  out[1] = in[1] * k;
  out[2] = in[2] * k;
}

// A material one step darker or lighter than the deck plating: barrels, bells,
// runway. Reading as the same metal matters more than the exact tone.
static hf_mat mat_shade(const hp *p, float k, float lift, float bevel, float shine, float glow, float grain) {
  float col[3];
  shade3(p->col_plate, k, col);
  return mat(p, col, lift, bevel, shine, glow, grain);
}

// A quad between two rows, spanning a fraction of the half-width. This is the
// unit of plating: everything the hull is made of is cut out of these.
static void band(const hp *p, const float *v, const float *m, float r0, float r1, float f0, float f1,
                 const hf_mat *mm) {
  float pts[8];
  const float x0 = p->mx, y0 = p->top;
  for (int i = 0; i < 4; i++) {
    const float r = (i == 0 || i == 3) ? r0 : r1;
    const float f = (i < 2) ? f0 : f1;
    float x, y;
    x = x0 + f * hw_at(p, v, m, r);
    y = y0 + r * p->ppc;
    pts[i * 2] = x;
    pts[i * 2 + 1] = y;
  }
  hf_cv_poly(&((hp *)p)->cv, pts, 4, mm);
}

// ── the passes ───────────────────────────────────────────────────────────────

// What the grid says a cell is. Only the plating pass needs this now: the
// armour that used to be drawn cell by cell is the deck itself, so what a panel
// looks like is read from the cells underneath it.
static uint8_t cell_kind_at(const hf_ship_design *d, int i, int j) {
  if (i < 0 || i >= d->gw || j < 0 || j >= d->gh) return HF_CELL_EMPTY;
  const uint8_t idx = d->grid[j * d->gw + i];
  if (idx == HF_MOD_NONE) return HF_CELL_EMPTY;
  return d->mods[idx].kind;
}

// The deck: large plates laid in frames, the seams between them thin and dark,
// and a raised belt along each flank on top of the lot.
//
// This pass decides whether a hull reads as a ship or as a grid. The failure mode
// is one plate per cell, which is what the module grid is and looks like a
// spreadsheet; so the panels here are laid out by a walk down the hull with
// seeded spans of one to four rows, jittered lane edges and a tone per panel.
// Nothing in the layout knows where the cells are.
//
// The belt is the strongest line on a ship after its outline, and it goes on
// last: drawn first it simply disappears under the plating, which is what
// happened to the first attempt — the "belt" came out as the dark gap between
// two panels instead of as a band of armour.
static void paint_plating(hp *p) {
  const float *curve = p->hw;
  const float *tang = p->hwt;
  const int gh = p->gh;
  const float inboard = 0.80f;

  // Panels, frame by frame.
  int j = 0;
  while (j < gh) {
    const int span = 1 + (int)(hf_cv_rand(&p->cv) * 3.4f);
    const float r0 = (float)j;
    const float r1 = (float)(j + span > gh ? gh : j + span);
    const float wob = hf_cv_range(&p->cv, -0.06f, 0.06f);
    const float lane[5] = {-inboard, -0.40f + wob, 0.02f + wob, 0.44f + wob, inboard};
    for (int lane_i = 0; lane_i < 4; lane_i++) {
      const float f0 = lane[lane_i], f1 = lane[lane_i + 1];
      if (f1 - f0 < 0.08f) continue;
      // What the grid has under the panel decides how heavy it is. This is the
      // only place the module grid reaches the paint, and it reaches it as a
      // tone rather than as an outline.
      const int mid_j = (int)((r0 + r1) * 0.5f);
      const uint8_t under = cell_kind_at(p->d, p->d->gw / 2, mid_j);
      const bool heavy = under == HF_CELL_ARMOR_HEAVY;
      const float t = tone_of(p, heavy ? 0.26f : 0.44f);
      float col[3];
      shade3((lane_i & 1) ? p->col_plate : p->col_plate2, t * (heavy ? 1.10f : 1.0f), col);
      // Hue as well as value, a different draw per panel. A deck of plates that
      // differ only in brightness is a grey deck however well it is lit; the
      // reference art reads as a mosaic because some plates are warmer than
      // others — a replaced plate, a different alloy, rust coming through paint.
      const float warm = hf_cv_range(&p->cv, -1.0f, 1.0f);
      col[0] += 0.045f * warm;
      col[1] += 0.018f * warm;
      col[2] -= 0.035f * warm;
      // One panel in eight is a plate off another ship: much darker, and the
      // strongest tone break on the deck.
      if (hf_cv_rand(&p->cv) < 0.125f) shade3(col, hf_cv_range(&p->cv, 0.58f, 0.76f), col);
      if (col[0] < 0.02f) col[0] = 0.02f;
      if (col[1] < 0.02f) col[1] = 0.02f;
      if (col[2] < 0.02f) col[2] = 0.02f;
      hf_mat m = mat(p, col, hf_cv_range(&p->cv, heavy ? 0.7f : 0.35f, heavy ? 1.1f : 0.7f),
                     hf_cv_range(&p->cv, 0.45f, 0.8f), hf_cv_range(&p->cv, 0.18f, 0.42f), 0.0f, 0.30f);
      // The plate stops short of its lane on both sides: what shows through is
      // the darker hull underneath, which is the seam.
      const float gap = 0.010f;
      band(p, curve, tang, r0 + 0.03f, r1 - 0.03f, f0 + (f0 > -inboard + 0.01f ? gap : 0.0f),
           f1 - (f1 < inboard - 0.01f ? gap : 0.0f), &m);
    }
    // One transverse groove per frame: the seam becomes a step in the height
    // field, and the light draws the shadow under the plate above it.
    const float y = p->top + r1 * p->ppc;
    const float half = hw_at(p, curve, tang, r1);
    hf_mat g = mat(p, p->col_dark, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    g.lift = -0.9f * p->ss;
    g.bevel = 0.35f * p->ss;
    hf_cv_box(&p->cv, p->mx, y, half * 0.95f, 0.45f * p->px, 0.0f, &g);
    j += span;
  }

  // The belt: armour along each flank, with a lit lip on its outboard edge and a
  // shadowed groove inboard of it.
  for (int side = -1; side <= 1; side += 2) {
    const float sgn = (float)side;
    hf_mat m = mat(p, p->col_plate, 1.0f, 0.9f, 0.34f, 0.0f, 0.28f);
    band(p, curve, tang, 0.4f, (float)gh - 0.4f, sgn * 0.995f, sgn * inboard, &m);
    hf_mat lip = mat(p, p->col_bone, 1.5f, 0.5f, 0.55f, 0.0f, 0.12f);
    band(p, curve, tang, 0.4f, (float)gh - 0.4f, sgn * 0.995f, sgn * 0.955f, &lip);
    hf_mat groove = mat(p, p->col_dark, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    groove.lift = -0.8f * p->ss;
    groove.bevel = 0.4f * p->ss;
    band(p, curve, tang, 0.4f, (float)gh - 0.4f, sgn * inboard, sgn * (inboard - 0.03f), &groove);
    // Rivets along the belt, which is where a hull's rivets actually are.
    hf_mat rivet = mat(p, p->col_bone, 1.4f, 0.35f, 0.5f, 0.0f, 0.1f);
    for (float r = 1.0f; r < (float)gh - 0.5f; r += 1.0f) {
      for (int k = 0; k < 2; k++) {
        float x, y;
        at(p, r + 0.3f + 0.4f * (float)k, sgn * hf_cv_range(&p->cv, 0.86f, 0.94f), &x, &y);
        hf_cv_ellipse(&p->cv, x, y, 0.42f * p->px, 0.42f * p->px, &rivet);
      }
    }
  }

  // Two lengthwise seams, so the hull is not a stack of bands.
  hf_mat seam = mat(p, p->col_dark, 0.0f, 0.0f, 0.05f, 0.0f, 0.0f);
  seam.lift = -0.75f * p->ss;
  seam.bevel = 0.35f * p->ss;
  for (int k = 0; k < 2; k++) {
    const float f = (k == 0) ? -0.34f : 0.30f;
    for (float r = 1.0f; r < (float)gh - 1.0f; r += 1.0f) {
      float x0, y0, x1, y1;
      at(p, r, f, &x0, &y0);
      at(p, r + 1.0f, f, &x1, &y1);
      hf_cv_capsule(&p->cv, x0, y0, x1, y1, 0.26f * p->px, &seam);
    }
  }

  // Repair patches: plates welded over the seams, which is where a hull that has
  // been in a fight stops looking new. Each one stands slightly above the deck it
  // covers, so its edges cast, and it carries a weld bead along one side.
  {
    const int n = 2 + (int)(hf_cv_rand(&p->cv) * 4.0f);
    for (int i = 0; i < n; i++) {
      const float r0 = hf_cv_range(&p->cv, 0.8f, (float)gh - 3.0f);
      const float span = hf_cv_range(&p->cv, 1.2f, 3.4f);
      const float f0 = hf_cv_range(&p->cv, -0.80f, 0.45f);
      const float wide = hf_cv_range(&p->cv, 0.16f, 0.42f);
      float col[3];
      shade3(p->col_plate2, hf_cv_range(&p->cv, 0.72f, 1.05f), col);
      const float warm = hf_cv_range(&p->cv, -1.0f, 1.0f);
      col[0] += 0.05f * warm;
      col[2] -= 0.04f * warm;
      hf_mat m = mat(p, col, hf_cv_range(&p->cv, 0.9f, 1.5f), 0.7f, 0.25f, 0.0f, 0.45f);
      band(p, p->hwb, p->hwbt, r0, r0 + span, f0, f0 + wide, &m);
      float x0, y0, x1, y1;
      at(p, r0 + 0.08f, f0, &x0, &y0);
      at(p, r0 + 0.08f, f0 + wide, &x1, &y1);
      hf_mat bead = mat(p, p->col_bone, 1.6f, 0.5f, 0.45f, 0.0f, 0.5f);
      hf_cv_capsule(&p->cv, x0, y0, x1, y1, 0.42f * p->px, &bead);
      hf_mat under = mat(p, p->col_dark, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
      under.opacity = 0.55f;
      under.lift = -0.4f * p->ss;
      hf_cv_capsule(&p->cv, x0, y0 + 0.5f * p->px, x1, y1 + 0.5f * p->px, 0.22f * p->px, &under);
    }
  }

  // Panel lines and hatch lines inside the panels: two pixels of darker grey, and
  // the whole difference between a plate and a slab of colour.
  hf_mat line = mat(p, p->col_dark, 0.0f, 0.0f, 0.05f, 0.0f, 0.0f);
  line.opacity = 0.6f;
  line.lift = -0.35f * p->ss;
  line.bevel = 0.30f * p->ss;
  int j2 = 0;
  while (j2 < gh) {
    const int span = 1 + (int)(hf_cv_rand(&p->cv) * 3.4f);
    const float r = (float)j2;
    const int n_lines = 1 + (int)(hf_cv_rand(&p->cv) * 2.0f);
    for (int k = 0; k < n_lines; k++) {
      const float f = hf_cv_range(&p->cv, -0.74f, 0.74f);
      float x0, y0, x1, y1;
      at(p, r + 0.15f, f, &x0, &y0);
      at(p, r + (float)span - 0.15f, f, &x1, &y1);
      hf_cv_capsule(&p->cv, x0, y0, x1, y1, 0.24f * p->px, &line);
    }
    j2 += span;
  }
}

// The spine: a raised ridge along the centre line wherever the grid says the
// hull is built around one. It is the one detail that reads at any zoom, which
// is why it is drawn from structure rather than from noise.
static void paint_spine(hp *p) {
  const hf_ship_design *d = p->d;
  int run_start = -1;
  for (int j = 0; j <= d->gh; j++) {
    bool spar = false;
    if (j < d->gh) {
      const int ci = d->gw / 2;
      const int idx = j * d->gw + ci;
      if (d->grid[idx] != HF_MOD_NONE) {
        const hf_module *mod = &d->mods[d->grid[idx]];
        spar = mod->kind == HF_CELL_SPAR || mod->kind == HF_CELL_REACTOR || mod->kind == HF_CELL_BRIDGE;
      }
    }
    if (spar && run_start < 0) run_start = j;
    if (!spar && run_start >= 0) {
      const float r0 = (float)run_start, r1 = (float)j;
      if (r1 - r0 >= 1.0f) {
        const float w = 0.17f;
        hf_mat m = mat(p, p->col_bone, 1.5f, 0.7f, 0.35f, 0.0f, 0.20f);
        for (float r = r0; r < r1; r += 1.0f) {
          const float rr = r + 1.0f > r1 ? r1 : r + 1.0f;
          hf_mat seg = m;
          seg.lift = (2.0f + hf_cv_rand(&p->cv) * 0.7f) * p->ss;
          band(p, p->hwb, p->hwbt, r + 0.06f, rr - 0.06f, -w, w, &seg);
        }
      }
      run_start = -1;
    }
  }
}

// One module, as a piece of the ship rather than as a cell of a grid.
static void paint_module(hp *p, const hf_module *m) {
  hf_canvas *c = &p->cv;
  const float s = p->px;
  const float cx = ((float)m->px + (float)m->pw * 0.5f) * s;
  const float cy = ((float)m->py + (float)m->ph * 0.5f) * s;
  const float hw = (float)m->pw * 0.5f * s;
  const float hh = (float)m->ph * 0.5f * s;

  switch (m->kind) {
  case HF_CELL_ARMOR:
  case HF_CELL_ARMOR_HEAVY:
    // Nothing. Armour *is* the deck: it is the surface the plating pass lays
    // down, and giving each armour cell its own beveled plate — which is what
    // the first version of this pass did — rules the whole ship into 16-pixel
    // squares with a groove around each one. What armour changes is the tone and
    // the height of the panel above it, which paint_plating reads out of the
    // grid for itself.
    break;
  case HF_CELL_STRUCTURE: {
    // Exposed frame: darker than the plating and set a little lower, with one
    // rib running fore and aft. The cross-brace that used to be here was drawn
    // on every structure cell, and since most of a hull's interior is structure,
    // the ship came out as a lattice of X's.
    float col[3];
    shade3(p->col_plate2, 1.0f, col);
    hf_mat face = mat(p, col, 0.15f, 0.7f, 0.22f, 0.0f, 0.3f);
    hf_cv_box(c, cx, cy, hw * 0.92f, hh * 0.92f, 0.0f, &face);
    hf_mat rib = mat(p, p->col_bone, 0.5f, 0.4f, 0.3f, 0.0f, 0.2f);
    hf_cv_capsule(c, cx, cy - hh * 0.85f, cx, cy + hh * 0.85f, 0.32f * s, &rib);
    break;
  }
  case HF_CELL_WEAPON: {
    // A turret: barbette, mount, and a barrel long enough to break the
    // silhouette, which is how a warship is recognised from above.
    hf_mat base = mat(p, p->col_plate2, 2.2f, 1.1f, 0.25f, 0.0f, 0.25f);
    hf_cv_ellipse(c, cx, cy, hw * 0.78f, hh * 0.78f, &base);
    hf_mat house = mat(p, p->col_bone, 3.6f, 0.9f, 0.35f, 0.0f, 0.2f);
    hf_cv_box(c, cx, cy, hw * 0.46f, hh * 0.42f, 1.2f * s, &house);
    hf_mat barrel = mat_shade(p, 0.55f, 4.4f, 0.5f, 0.45f, 0.0f, 0.1f);
    const float len = hh * 2.1f;
    hf_cv_capsule(c, cx, cy, cx, cy - len, 1.5f * s, &barrel);
    hf_mat muzzle = mat(p, p->col_dark, 4.2f, 0.4f, 0.1f, 0.0f, 0.0f);
    hf_cv_ellipse(c, cx, cy - len, 1.2f * s, 1.2f * s, &muzzle);
    break;
  }
  case HF_CELL_ENGINE: {
    // Nozzle: a bell, a collar, and a throat that is hot. The glow is written
    // into the emission buffer, so the renderer's bloom picks it up the same way
    // it picks up a muzzle flash.
    hf_mat bell = mat_shade(p, 0.5f, 2.6f, 1.0f, 0.4f, 0.0f, 0.2f);
    hf_cv_box(c, cx, cy + hh * 0.15f, hw * 0.62f, hh * 0.85f, 1.0f * s, &bell);
    hf_mat collar = mat(p, p->col_bone, 3.4f, 0.7f, 0.5f, 0.0f, 0.15f);
    hf_cv_box(c, cx, cy - hh * 0.45f, hw * 0.70f, 1.3f * s, 0.6f * s, &collar);
    hf_mat throat = mat(p, p->col_hot, 1.6f, 1.6f, 0.2f, 1.0f, 0.0f);
    hf_cv_ellipse(c, cx, cy + hh * 0.62f, hw * 0.42f, hh * 0.34f, &throat);
    break;
  }
  case HF_CELL_REACTOR: {
    hf_mat drum = mat(p, p->col_plate2, 2.6f, 1.2f, 0.3f, 0.0f, 0.2f);
    hf_cv_ellipse(c, cx, cy, hw * 1.0f, hh * 1.0f, &drum);
    hf_mat ring = mat(p, p->col_hot, 3.0f, 1.0f, 0.4f, 0.75f, 0.0f);
    hf_cv_arc(c, cx, cy, hw * 0.62f, hw * 0.74f, 0.0f, 6.28f, &ring);
    hf_mat cap = mat(p, p->col_bone, 3.8f, 0.8f, 0.45f, 0.0f, 0.2f);
    hf_cv_ellipse(c, cx, cy, hw * 0.40f, hh * 0.40f, &cap);
    break;
  }
  case HF_CELL_BRIDGE: {
    hf_mat tower = mat(p, p->col_plate2, 3.2f, 1.1f, 0.3f, 0.0f, 0.25f);
    hf_cv_box(c, cx, cy, hw * 0.80f, hh * 0.80f, 1.4f * s, &tower);
    hf_mat deck = mat(p, p->col_bone, 4.4f, 0.7f, 0.4f, 0.0f, 0.2f);
    hf_cv_box(c, cx, cy - hh * 0.25f, hw * 0.62f, hh * 0.30f, 1.0f * s, &deck);
    // Windows: small, warm, and the only thing on the hull that is not lit by
    // the key light.
    hf_mat win = mat(p, p->col_hot, 0.0f, 0.3f, 0.0f, 1.0f, 0.0f);
    for (int i = -1; i <= 1; i++) {
      hf_cv_box(c, cx + (float)i * hw * 0.34f, cy - hh * 0.25f, 0.9f * s, 0.7f * s, 0.0f, &win);
    }
    hf_mat mast = mat(p, p->col_bone, 5.0f, 0.6f, 0.4f, 0.0f, 0.0f);
    hf_cv_capsule(c, cx, cy - hh * 0.4f, cx, cy - hh * 1.5f, 0.7f * s, &mast);
    break;
  }
  case HF_CELL_HANGAR: {
    // A recess with a lit deck at the bottom of it: the one place on a hull
    // where the surface is *below* the plating rather than above it.
    hf_mat pit = mat(p, p->col_dark, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    pit.lift = -2.2f * s;
    pit.bevel = 1.6f * s;
    hf_cv_box(c, cx, cy, hw * 0.92f, hh * 0.92f, 0.0f, &pit);
    hf_mat deck = mat(p, p->col_hot, 0.0f, 0.6f, 0.0f, 0.55f, 0.0f);
    for (int i = -1; i <= 1; i++) {
      hf_cv_box(c, cx + (float)i * hw * 0.5f, cy, 0.8f * s, hh * 0.8f, 0.0f, &deck);
    }
    break;
  }
  case HF_CELL_FUEL:
  case HF_CELL_MAGAZINE: {
    hf_mat tank = mat(p, p->col_plate2, 2.8f, 1.5f, 0.42f, 0.0f, 0.2f);
    hf_cv_capsule(c, cx, cy - hh * 0.7f, cx, cy + hh * 0.7f, hw * 0.55f, &tank);
    hf_mat stripe = mat(p, m->kind == HF_CELL_MAGAZINE ? p->col_trim : p->col_bone, 2.8f, 0.8f, 0.3f, 0.0f, 0.0f);
    hf_cv_box(c, cx, cy, hw * 0.58f, 1.1f * s, 0.0f, &stripe);
    break;
  }
  case HF_CELL_SENSOR: {
    hf_mat mast = mat(p, p->col_bone, 2.0f, 0.6f, 0.3f, 0.0f, 0.0f);
    hf_cv_capsule(c, cx, cy + hh * 0.6f, cx, cy - hh * 0.4f, 0.6f * s, &mast);
    hf_mat dish = mat(p, p->col_bone, 3.2f, 0.7f, 0.5f, 0.0f, 0.1f);
    hf_cv_ellipse(c, cx, cy - hh * 0.5f, hw * 0.62f, hh * 0.42f, &dish);
    break;
  }
  case HF_CELL_RCS: {
    hf_mat port = mat(p, p->col_dark, 0.0f, 0.5f, 0.1f, 0.0f, 0.0f);
    port.lift = -0.8f * s;
    for (int i = -1; i <= 1; i++) {
      hf_cv_box(c, cx + (float)i * hw * 0.45f, cy, 0.8f * s, hh * 0.5f, 0.0f, &port);
    }
    break;
  }
  default:
    break;
  }
}

// Greebles: the small business that fills a deck on every reference hull —
// boxes of equipment, pipe runs, hatches, drums. Placed with the canvas RNG and
// kept inside the silhouette by construction.
static void paint_greebles(hp *p) {
  hf_canvas *c = &p->cv;
  const int count = p->gh * 5;
  for (int i = 0; i < count; i++) {
    const float row = hf_cv_range(c, 0.6f, (float)p->gh - 0.6f);
    const float f = hf_cv_range(c, -0.86f, 0.86f);
    float x, y;
    at(p, row, f, &x, &y);
    const float local_hw = hw_at(p, p->hw, p->hwt, row);
    if (fabsf(f) * local_hw > local_hw - 3.0f * p->px) continue; // hard against the edge
    const float w = hf_cv_range(c, 1.4f, 4.2f) * p->px;
    const float h = hf_cv_range(c, 1.4f, 4.8f) * p->px;
    const int roll = (int)hf_cv_range(c, 0.0f, 6.0f);
    const float lift = hf_cv_range(c, 0.7f, 2.6f);
    switch (roll) {
    case 0: { // equipment box
      hf_mat m = mat(p, p->col_bone, lift, 1.1f, 0.28f, 0.0f, 0.3f);
      hf_cv_box(c, x, y, w, h, 0.8f * p->px, &m);
      break;
    }
    case 1: { // pipe run, fore and aft
      hf_mat m = mat(p, p->col_plate2, lift * 0.8f, 0.9f, 0.4f, 0.0f, 0.15f);
      hf_cv_capsule(c, x, y - hf_cv_range(c, 4.0f, 12.0f) * p->px, x, y + hf_cv_range(c, 4.0f, 12.0f) * p->px,
                    w * 0.30f, &m);
      break;
    }
    case 2: { // vent: a recess with slats
      hf_mat m = mat(p, p->col_dark, 0.0f, 0.8f, 0.05f, 0.0f, 0.0f);
      m.lift = -1.0f * p->ss;
      hf_cv_box(c, x, y, w * 1.3f, h * 1.1f, 0.6f * p->px, &m);
      hf_mat slat = mat(p, p->col_plate2, 0.4f, 0.4f, 0.2f, 0.0f, 0.0f);
      for (int k = -1; k <= 1; k++) hf_cv_box(c, x + (float)k * w * 0.5f, y, 0.4f * p->px, h * 0.8f, 0.0f, &slat);
      break;
    }
    case 3: { // hatch
      hf_mat m = mat_shade(p, 1.25f, lift * 0.7f, 1.3f, 0.3f, 0.0f, 0.2f);
      hf_cv_ellipse(c, x, y, w, h * 0.9f, &m);
      hf_mat ring = mat(p, p->col_dark, lift * 0.7f, 0.5f, 0.1f, 0.0f, 0.0f);
      hf_cv_arc(c, x, y, w * 0.62f, w * 0.86f, 0.0f, 6.28f, &ring);
      break;
    }
    case 4: { // drums
      hf_mat m = mat(p, p->col_trim, lift * 0.8f, 0.9f, 0.35f, 0.0f, 0.25f);
      const int n = 2 + (int)hf_cv_range(c, 0.0f, 2.0f);
      for (int k = 0; k < n; k++) {
        hf_cv_ellipse(c, x + (float)k * w * 1.5f, y, w * 0.55f, h * 0.55f, &m);
      }
      break;
    }
    default: { // antenna
      hf_mat m = mat(p, p->col_bone, lift, 0.4f, 0.4f, 0.0f, 0.0f);
      hf_cv_capsule(c, x, y, x, y - h * 2.4f, 0.35f * p->px, &m);
      break;
    }
    }
  }
}

// Deck furniture: the things a hull carries that are *placed* rather than
// scattered — walkways with their rails, containers in rows, conduit runs with
// brackets, mooring cleats.
//
// The greeble pass below sprinkles equipment, and sprinkling is what it looks
// like: a hull covered in unrelated little boxes. What the reference art has is
// order — a walkway that runs the length of the ship with rails on it, boxes
// stacked along it two deep, pipes following the same line. Order is also what
// survives being drawn at a third of its size in a fight: a row of five boxes
// still reads as a row of five boxes when each one is a single pixel.
static void paint_furniture(hp *p) {
  hf_canvas *c = &p->cv;
  const int gh = p->gh;
  const float inboard = 0.80f;

  // Walkways down both flanks, just inside the belt, with rails and posts.
  for (int side = -1; side <= 1; side += 2) {
    const float f = (float)side * (inboard - 0.085f);
    hf_mat walk = mat(p, p->col_plate2, 0.5f, 0.6f, 0.22f, 0.0f, 0.35f);
    hf_mat rail = mat(p, p->col_bone, 1.5f, 0.4f, 0.45f, 0.0f, 0.1f);
    const float r0 = 1.2f, r1 = (float)gh - 1.2f;
    for (float r = r0; r < r1; r += 1.0f) {
      float x0, y0, x1, y1;
      at(p, r, f, &x0, &y0);
      at(p, r + 1.0f > r1 ? r1 : r + 1.0f, f, &x1, &y1);
      hf_cv_capsule(c, x0, y0, x1, y1, 0.75f * p->px, &walk);
      const float off = (float)side * 0.055f * hw_at(p, p->hw, p->hwt, r);
      hf_cv_capsule(c, x0 + off, y0, x1 + off, y1, 0.22f * p->px, &rail);
      if (((int)r & 1) == 0) hf_cv_capsule(c, x0, y0, x0 + off, y0, 0.20f * p->px, &rail);
    }
  }

  // Container rows amidships: two deep, along the walkway, in the faction's own
  // accent, so a fleet's cargo reads as that fleet's.
  float col[3];
  shade3(p->col_trim, 0.55f, col);
  for (int side = -1; side <= 1; side += 2) {
    const float c0 = (float)gh * 0.26f, c1 = (float)gh * 0.66f;
    for (float r = c0; r < c1; r += 1.0f) {
      if (hf_cv_rand(c) < 0.45f) continue;
      for (int k = 0; k < 2; k++) {
        const float f = (float)side * (inboard - 0.20f - 0.085f * (float)k);
        float x, y;
        at(p, r + 0.5f, f, &x, &y);
        float cc[3];
        shade3(col, 0.85f + 0.22f * hf_cv_range(c, 0.0f, 3.0f), cc);
        hf_mat m = mat(p, cc, hf_cv_range(c, 1.4f, 2.1f), 0.55f, 0.3f, 0.0f, 0.3f);
        hf_cv_box(c, x, y, 0.9f * p->px, 1.6f * p->px, 0.35f * p->px, &m);
      }
    }
  }

  // Conduit runs: three long pipes at seeded fractions, with brackets — the
  // detail that says a hull was plumbed rather than decorated.
  for (int k = 0; k < 3; k++) {
    const float f = hf_cv_range(c, -0.70f, 0.70f);
    const float r0 = hf_cv_range(c, 0.6f, 2.0f);
    const float r1 = (float)gh - hf_cv_range(c, 0.6f, 2.5f);
    if (r1 - r0 < 3.0f) continue;
    hf_mat pipe = mat(p, p->col_plate2, 1.7f, 0.5f, 0.5f, 0.0f, 0.15f);
    float px0, py0, px1, py1;
    at(p, r0, f, &px0, &py0);
    at(p, r1, f, &px1, &py1);
    hf_cv_capsule(c, px0, py0, px1, py1, 0.42f * p->px, &pipe);
    hf_mat bracket = mat(p, p->col_bone, 1.9f, 0.35f, 0.4f, 0.0f, 0.1f);
    for (float r = r0 + 1.0f; r < r1; r += 2.0f) {
      float x, y;
      at(p, r, f, &x, &y);
      hf_cv_box(c, x, y, 0.85f * p->px, 0.28f * p->px, 0.0f, &bracket);
    }
  }

  // Cleats along the belt: a row of dots, the cheapest detail on the ship and
  // one of the few that survives a small draw.
  hf_mat cleat = mat(p, p->col_bone, 1.9f, 0.35f, 0.5f, 0.0f, 0.15f);
  for (float r = 1.5f; r < (float)gh - 1.0f; r += 1.0f) {
    for (int side = -1; side <= 1; side += 2) {
      float x, y;
      at(p, r, (float)side * (inboard - 0.03f), &x, &y);
      hf_cv_box(c, x, y, 0.5f * p->px, 0.5f * p->px, 0.15f * p->px, &cleat);
    }
  }
}

// The ship's own colours: a stripe down each flank and a chevron at the bow, in
// the faction's accent.
//
// This is the pass that has to work when the hull is sixty pixels long. Panels,
// rivets and greebles are what make a ship look built when it is close; at
// fighting distance what a player recognises is where a ship's colours are and
// which way its nose points. So the marking is large, flat and nearly unshaded,
// and it goes on before the weathering, so it reads as paint on metal that has
// been used rather than ink on a diagram.
static void paint_insignia(hp *p) {
  const int gh = p->gh;
  const float inboard = 0.80f;
  float col[3];
  shade3(p->col_trim, 1.08f, col);
  for (int side = -1; side <= 1; side += 2) {
    hf_mat m = mat(p, col, 0.6f, 0.5f, 0.25f, 0.03f, 0.2f);
    m.opacity = 0.92f;
    band(p, p->hwb, p->hwbt, (float)gh * 0.30f, (float)gh * 0.62f, (float)side * (inboard - 0.30f),
         (float)side * (inboard - 0.20f), &m);
  }
  // A chevron across the bow, pointing the way the ship does.
  hf_mat m = mat(p, col, 0.7f, 0.5f, 0.3f, 0.05f, 0.15f);
  m.opacity = 0.88f;
  for (int side = -1; side <= 1; side += 2) {
    float x0, y0, x1, y1;
    at(p, 1.1f, (float)side * 0.72f, &x0, &y0);
    at(p, 2.6f, 0.0f, &x1, &y1);
    hf_cv_capsule(&p->cv, x0, y0, x1, y1, 0.55f * p->px, &m);
  }
}

// Weathering: rust running aft, soot around the working parts, and the odd
// plate replaced from another ship.
//
// This is the pass that stops a hull looking manufactured five minutes ago, and
// it is deliberately cheap: a stain has no height, so it costs one translucent
// shape each and cannot disturb the relief the light is reading. Runs go aft
// because a ship under thrust is a ship in a slipstream — the reference art says
// the same thing in the same direction on every hull in it.
static void paint_wear(hp *p) {
  hf_canvas *c = &p->cv;
  const int gh = p->gh;
  const int n = 3 + gh / 4;
  for (int i = 0; i < n; i++) {
    const float row = hf_cv_range(c, 1.0f, (float)gh - 1.5f);
    const float f = hf_cv_range(c, -0.88f, 0.88f);
    float x, y;
    at(p, row, f, &x, &y);
    const float hw = hw_at(p, p->hw, p->hwt, row);
    float col[3];
    const int roll = (int)hf_cv_range(c, 0.0f, 3.0f);
    if (roll == 0) {
      // A plate off another ship: flat, dark, and a different tone entirely.
      col[0] = p->col_plate2[0] * 0.45f;
      col[1] = p->col_plate2[1] * 0.42f;
      col[2] = p->col_plate2[2] * 0.40f;
    } else if (roll == 1) {
      // Soot.
      col[0] = 0.05f;
      col[1] = 0.05f;
      col[2] = 0.055f;
    } else if (p->flesh) {
      col[0] = 0.18f;
      col[1] = 0.07f;
      col[2] = 0.08f;
    } else {
      // Rust, pulled from the faction's own accent so a fleet still reads as a
      // fleet: Hegemony rust is not pirate rust.
      col[0] = p->col_trim[0] * 0.34f + 0.24f;
      col[1] = p->col_trim[1] * 0.22f + 0.09f;
      col[2] = p->col_trim[2] * 0.12f + 0.04f;
    }
    hf_mat m = mat(p, col, 0.0f, 3.0f, 0.1f, 0.0f, 0.9f);
    m.opacity = (roll == 0) ? 0.34f : 0.20f;
    const float w = hf_cv_range(c, 0.9f, 2.2f) * p->px;
    const float len = hf_cv_range(c, 3.0f, 9.0f) * p->px;
    const float drift = hf_cv_range(c, -0.25f, 0.25f) * hw;
    hf_cv_capsule(c, x, y, x + drift, y + len, w, &m);
    if (roll != 0) {
      // A second, wider and fainter blob, which is what keeps a stain from
      // reading as a painted stripe.
      hf_mat soft = m;
      soft.opacity = m.opacity * 0.45f;
      hf_cv_ellipse(c, x + drift * 0.5f, y + len * 0.5f, w * 1.6f, len * 0.6f, &soft);
    }
  }
}

// Running lights along both flanks and a few windows, all emissive. They are
// what tells the player which way a hull is pointing when it is only a shape.
static void paint_lights(hp *p) {
  hf_canvas *c = &p->cv;
  const int every = p->gh > 10 ? 3 : 2;
  for (int j = 1; j < p->gh; j += every) {
    for (int side = -1; side <= 1; side += 2) {
      const float f = side > 0 ? 0.86f : -0.86f;
      float x, y;
      at(p, (float)j + 0.5f, f, &x, &y);
      const float hw = hw_at(p, p->hw, p->hwt, (float)j + 0.5f);
      if (hw < 0.35f * p->ppc) continue;
      const float col[3] = {(side > 0) ? p->col_trim[0] : 0.95f, (side > 0) ? p->col_trim[1] : 0.35f,
                            (side > 0) ? p->col_trim[2] : 0.28f};
      hf_mat m = mat(p, col, 1.0f, 0.5f, 0.3f, 1.0f, 0.0f);
      hf_cv_ellipse(c, x, y, 0.85f * p->px, 0.85f * p->px, &m);
    }
  }
  // A handful of lit windows amidships: the hull is crewed, and at this zoom
  // three warm pixels say so.
  const int n = 3 + p->gh / 3;
  for (int i = 0; i < n; i++) {
    const float row = hf_cv_range(c, 1.0f, (float)p->gh - 1.0f);
    const float f = hf_cv_range(c, -0.5f, 0.5f);
    float x, y;
    at(p, row, f, &x, &y);
    hf_mat m = mat(p, p->col_hot, 0.4f, 0.3f, 0.0f, 1.0f, 0.0f);
    hf_cv_box(c, x, y, 0.7f * p->px, 0.5f * p->px, 0.0f, &m);
  }
}

// What the archetype adds on top of the shared hull: a tower, a deck, pods,
// a ram. The grid is the same either way — this is the silhouette's business.
static void paint_archetype(hp *p) {
  hf_canvas *c = &p->cv;
  const hf_ship_design *d = p->d;
  switch ((hf_hull_archetype)d->archetype) {
  case HF_HULL_TOWER: {
    const float r0 = (float)d->gh * 0.30f, r1 = (float)d->gh * 0.62f;
    hf_mat m = mat(p, p->col_plate, 2.6f, 2.4f, 0.28f, 0.0f, 0.2f);
    band(p, p->hwb, p->hwbt, r0, r1, -0.34f, 0.34f, &m);
    hf_mat top = mat(p, p->col_bone, 4.6f, 2.0f, 0.35f, 0.0f, 0.2f);
    band(p, p->hwb, p->hwbt, r0 + 0.6f, r1 - 0.6f, -0.22f, 0.22f, &top);
    hf_mat win = mat(p, p->col_hot, 4.6f, 0.4f, 0.0f, 1.0f, 0.0f);
    for (float r = r0 + 1.0f; r < r1 - 0.5f; r += 1.4f) {
      float x, y;
      at(p, r, 0.0f, &x, &y);
      const float hw = hw_at(p, p->hwb, p->hwbt, r);
      hf_cv_box(c, x - hw * 0.22f, y, 0.6f * p->px, 0.5f * p->px, 0.0f, &win);
      hf_cv_box(c, x + hw * 0.22f, y, 0.6f * p->px, 0.5f * p->px, 0.0f, &win);
    }
    break;
  }
  case HF_HULL_SPINE: {
    hf_mat m = mat(p, p->col_bone, 2.4f, 2.6f, 0.3f, 0.0f, 0.25f);
    band(p, p->hwb, p->hwbt, 1.0f, (float)d->gh - 1.0f, -0.16f, 0.16f, &m);
    break;
  }
  case HF_HULL_OUTRIGGER: {
    // Pods on struts. Drawn last of the structural passes so the struts go
    // under the pods and not over them.
    hf_mat strut = mat(p, p->col_bone, 1.8f, 1.0f, 0.3f, 0.0f, 0.15f);
    hf_mat pod = mat(p, p->col_plate2, 3.0f, 3.4f, 0.3f, 0.0f, 0.25f);
    for (int side = -1; side <= 1; side += 2) {
      for (float r = 2.0f; r < (float)d->gh - 2.0f; r += 4.0f) {
        float x, y;
        at(p, r, (float)side * 0.98f, &x, &y);
        hf_cv_capsule(c, x - (float)side * 3.0f * p->px, y, x + (float)side * 2.0f * p->px, y, 0.9f * p->px, &strut);
      }
      for (float r = 2.5f; r < (float)d->gh - 2.0f; r += 5.0f) {
        float x, y;
        at(p, r, (float)side * 1.06f, &x, &y);
        const float len = hf_cv_range(c, 3.0f, 6.0f) * p->px;
        hf_cv_capsule(c, x, y - len, x, y + len, 2.2f * p->px, &pod);
      }
    }
    break;
  }
  case HF_HULL_RAM: {
    hf_mat m = mat(p, p->col_bone, 2.0f, 3.0f, 0.35f, 0.0f, 0.2f);
    band(p, p->hwb, p->hwbt, 0.0f, 1.8f, -0.9f, 0.9f, &m);
    hf_mat edge = mat_shade(p, 0.5f, 2.6f, 1.6f, 0.4f, 0.0f, 0.1f);
    band(p, p->hwb, p->hwbt, 0.7f, 1.1f, -0.9f, 0.9f, &edge);
    break;
  }
  case HF_HULL_DECK: {
    // A flight deck: a flat run the length of the hull with a marked centre
    // line and deck-edge lights, and the towers kept off it.
    hf_mat m = mat_shade(p, 0.72f, 1.0f, 1.0f, 0.16f, 0.0f, 0.15f);
    band(p, p->hwb, p->hwbt, 1.2f, (float)d->gh - 1.2f, -0.42f, 0.42f, &m);
    hf_mat mark = mat(p, p->col_trim, 0.8f, 0.6f, 0.2f, 0.15f, 0.0f);
    for (float r = 2.0f; r < (float)d->gh - 2.0f; r += 2.0f) {
      float x, y;
      at(p, r, 0.0f, &x, &y);
      hf_cv_box(c, x, y, 0.7f * p->px, 2.6f * p->px, 0.0f, &mark);
    }
    break;
  }
  case HF_HULL_SEGMENTED: {
    hf_mat join = mat(p, p->col_dark, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    join.lift = -1.4f * p->ss;
    join.bevel = 2.2f * p->ss;
    for (float r = 2.0f; r < (float)d->gh - 1.5f; r += 3.0f) {
      const float hw = hw_at(p, p->hw, p->hwt, r);
      hf_cv_box(c, p->mx, p->top + r * p->ppc, hw * 0.96f, 1.1f * p->px, 0.0f, &join);
    }
    break;
  }
  case HF_HULL_SAC: {
    for (int i = 0; i < 5; i++) {
      const float r = hf_cv_range(c, 1.5f, (float)d->gh - 1.5f);
      const float f = hf_cv_range(c, -0.6f, 0.6f);
      float x, y;
      at(p, r, f, &x, &y);
      const float rad = hf_cv_range(c, 2.6f, 5.0f) * p->px;
      hf_mat m = mat(p, p->col_plate, 1.4f, 4.0f, 0.5f, 0.35f, 0.2f);
      hf_cv_ellipse(c, x, y, rad, rad * 1.25f, &m);
    }
    break;
  }
  default:
    break;
  }
}

// A mark: the one piece of business a named hull has that nothing else does.
static void paint_mark(hp *p) {
  hf_canvas *c = &p->cv;
  const hf_ship_design *d = p->d;
  const float gh = (float)d->gh;
  switch ((hf_hull_mark)d->mark) {
  case HF_MARK_BATTERY: {
    hf_mat m = mat(p, p->col_bone, 2.0f, 1.6f, 0.3f, 0.0f, 0.2f);
    for (float r = 2.0f; r < gh - 2.0f; r += 2.0f) {
      for (int side = -1; side <= 1; side += 2) {
        float x, y;
        at(p, r, (float)side * 0.72f, &x, &y);
        hf_cv_box(c, x, y, 2.0f * p->px, 2.2f * p->px, 1.0f * p->px, &m);
        hf_mat barrel = mat_shade(p, 0.5f, 3.0f, 0.6f, 0.4f, 0.0f, 0.0f);
        hf_cv_capsule(c, x, y, x, y - 3.4f * p->px, 0.55f * p->px, &barrel);
      }
    }
    break;
  }
  case HF_MARK_SPINAL: {
    hf_mat m = mat(p, p->col_bone, 3.0f, 2.0f, 0.35f, 0.0f, 0.15f);
    band(p, p->hwb, p->hwbt, gh * 0.25f, gh * 0.75f, -0.20f, 0.20f, &m);
    hf_mat coil = mat(p, p->col_trim, 3.4f, 0.8f, 0.4f, 0.1f, 0.0f);
    for (float r = gh * 0.28f; r < gh * 0.72f; r += 0.8f) {
      float x, y;
      at(p, r, 0.0f, &x, &y);
      hf_cv_ellipse(c, x, y, 2.2f * p->px, 0.7f * p->px, &coil);
    }
    break;
  }
  case HF_MARK_HANGAR: {
    paint_module(p, &(hf_module){.kind = HF_CELL_HANGAR,
                                 .px = (int16_t)((p->d->gw / 2 - 1) * HF_PX_PER_CELL),
                                 .py = (int16_t)((p->d->gh / 3) * HF_PX_PER_CELL),
                                 .pw = (int16_t)(2 * HF_PX_PER_CELL),
                                 .ph = (int16_t)(3 * HF_PX_PER_CELL)});
    break;
  }
  case HF_MARK_GOTHIC: {
    hf_mat rib = mat(p, p->col_bone, 2.2f, 2.0f, 0.3f, 0.0f, 0.2f);
    for (float r = 1.5f; r < gh - 1.0f; r += 2.0f) {
      const float hw = hw_at(p, p->hw, p->hwt, r);
      hf_cv_box(c, p->mx, p->top + r * p->ppc, hw * 0.98f, 0.8f * p->px, 0.4f * p->px, &rib);
    }
    for (int i = 0; i < 4; i++) {
      const float r = 2.0f + (float)i * 2.5f;
      if (r > gh - 2.0f) break;
      float x, y;
      at(p, r, 0.0f, &x, &y);
      hf_mat spire = mat(p, p->col_bone, 6.0f, 1.2f, 0.4f, 0.0f, 0.1f);
      hf_cv_capsule(c, x, y, x, y - 4.0f * p->px, 0.8f * p->px, &spire);
    }
    break;
  }
  case HF_MARK_FORGE: {
    hf_mat gantry = mat(p, p->col_trim, 2.4f, 1.4f, 0.3f, 0.0f, 0.25f);
    for (int i = 0; i < 4; i++) {
      const float r = hf_cv_range(c, 1.5f, gh - 1.5f);
      const float f = hf_cv_range(c, -0.8f, 0.8f);
      float x, y;
      at(p, r, f, &x, &y);
      hf_cv_capsule(c, x - 3.2f * p->px, y, x + 3.2f * p->px, y, 0.9f * p->px, &gantry);
      hf_cv_capsule(c, x + (f > 0 ? 3.2f : -3.2f) * p->px, y, x + (f > 0 ? 3.2f : -3.2f) * p->px, y + 4.0f * p->px,
                    0.7f * p->px, &gantry);
    }
    hf_mat stack = mat_shade(p, 0.45f, 4.0f, 1.0f, 0.3f, 0.0f, 0.1f);
    hf_cv_capsule(c, p->mx + hw_at(p, p->hwb, p->hwbt, gh * 0.4f) * 0.35f,
                  p->top + gh * 0.4f * p->ppc, p->mx + hw_at(p, p->hwb, p->hwbt, gh * 0.4f) * 0.35f,
                  p->top + (gh * 0.4f - 2.2f) * p->ppc, 1.3f * p->px, &stack);
    break;
  }
  case HF_MARK_PATCHWORK: {
    // Mismatched plates: the point is that the seams are visible, so each patch
    // is a different tone and a different height.
    for (int i = 0; i < 14; i++) {
      const float r0 = hf_cv_range(c, 0.5f, gh - 2.0f);
      const float f0 = hf_cv_range(c, -0.9f, 0.5f);
      float col[3];
      shade3(p->col_plate2, hf_cv_range(c, 0.75f, 1.25f), col);
      col[0] += hf_cv_range(c, -0.05f, 0.09f);
      hf_mat m = mat(p, col, hf_cv_range(c, 0.6f, 2.4f), 1.4f, 0.2f, 0.0f, 0.35f);
      band(p, p->hwb, p->hwbt, r0, r0 + hf_cv_range(c, 1.0f, 2.6f), f0, f0 + hf_cv_range(c, 0.2f, 0.5f), &m);
    }
    break;
  }
  case HF_MARK_RIBS: {
    hf_mat bone = mat(p, p->col_bone, 2.6f, 2.6f, 0.35f, 0.0f, 0.15f);
    for (float r = 1.0f; r < gh - 1.0f; r += 1.0f) {
      const float hw = hw_at(p, p->hwb, p->hwbt, r);
      hf_cv_capsule(c, p->mx - hw * 0.9f, p->top + r * p->ppc, p->mx + hw * 0.9f, p->top + r * p->ppc,
                    1.1f * p->px, &bone);
    }
    break;
  }
  case HF_MARK_HIVE: {
    for (int i = 0; i < 10; i++) {
      const float r = hf_cv_range(c, 1.0f, gh - 1.0f);
      const float f = hf_cv_range(c, -0.7f, 0.7f);
      float x, y;
      at(p, r, f, &x, &y);
      const float rad = hf_cv_range(c, 1.8f, 3.6f) * p->px;
      float hive_col[3];
      shade3(p->col_trim, 0.78f, hive_col);
      hf_mat m = mat(p, hive_col, 1.2f, 3.0f, 0.55f, 0.5f, 0.2f);
      hf_cv_ellipse(c, x, y, rad, rad, &m);
    }
    break;
  }
  default:
    break;
  }
}

// Growths: what a living hull has where a built one has deck furniture.
//
// The first version of the flesh skin was ribs over a membrane and a handful of
// sacs, and next to the metal hulls it looked unfinished — the metal hulls had
// walkways, cargo, pipes and cleats, and the living ones had a texture. This is
// the same *idea* in the other vocabulary: rows of nodules along the flanks where
// the walkways are, a ridge of them down the spine, and tendrils where a built
// hull would run a conduit. Nothing here is drawn on a built hull and nothing on
// a built hull is drawn here — the shapes are what separates the two.
static void paint_growths(hp *p) {
  hf_canvas *c = &p->cv;
  const int gh = p->gh;
  for (int side = -1; side <= 1; side += 2) {
    const float f = (float)side * 0.66f;
    for (float r = 1.5f; r < (float)gh - 1.5f; r += 0.9f) {
      float x, y;
      at(p, r, f + hf_cv_range(c, -0.05f, 0.05f), &x, &y);
      const float rad = hf_cv_range(c, 1.1f, 2.4f) * p->px;
      hf_mat m = mat(p, p->col_bone, hf_cv_range(c, 0.6f, 1.6f), rad * 0.9f, 0.5f, 0.15f, 0.3f);
      hf_cv_ellipse(c, x, y, rad, rad * 1.25f, &m);
    }
  }
  // A ridge down the spine: bigger nodules, some of them lit from inside.
  for (float r = 1.2f; r < (float)gh - 1.2f; r += hf_cv_range(c, 1.1f, 2.2f)) {
    float x, y;
    at(p, r, hf_cv_range(c, -0.12f, 0.12f), &x, &y);
    const float rad = hf_cv_range(c, 1.6f, 3.2f) * p->px;
    const bool lit = hf_cv_rand(c) < 0.4f;
    hf_mat m = mat(p, lit ? p->col_hot : p->col_bone, hf_cv_range(c, 1.0f, 2.2f), rad, 0.55f,
                   lit ? 0.7f : 0.0f, 0.25f);
    hf_cv_ellipse(c, x, y, rad, rad * 1.4f, &m);
  }
  // Tendrils, aft-curving, where a built hull would have a pipe run.
  for (int k = 0; k < 4; k++) {
    const float f = hf_cv_range(c, -0.7f, 0.7f);
    const float r0 = hf_cv_range(c, 1.0f, 3.0f);
    const float r1 = (float)gh - hf_cv_range(c, 1.0f, 3.0f);
    if (r1 - r0 < 3.0f) continue;
    hf_mat m = mat(p, p->col_bone, 0.8f, 0.6f, 0.45f, 0.0f, 0.3f);
    float x0, y0, x1, y1;
    at(p, r0, f, &x0, &y0);
    at(p, r1, f + hf_cv_range(c, -0.12f, 0.12f), &x1, &y1);
    hf_cv_capsule(c, x0, y0, x1, y1, hf_cv_range(c, 0.3f, 0.6f) * p->px, &m);
  }
}

// Grown hulls: ribs over a membrane, sacs, and no plating at all. The grid is
// unchanged — a carapace plate is an armour module — so this is a skin.
static void paint_flesh(hp *p) {
  hf_canvas *c = &p->cv;
  const hf_ship_design *d = p->d;
  const float gh = (float)d->gh;
  const float dark[3] = {p->col_hull[0] * 0.40f, p->col_hull[1] * 0.30f, p->col_hull[2] * 0.32f};
  hf_mat membrane = mat(p, dark, 0.6f, 3.0f, 0.35f, 0.0f, 0.35f);
  band(p, p->hw, p->hwt, 0.4f, gh - 0.4f, -0.98f, 0.98f, &membrane);
  // Ribs across the body, thicker at the shoulder.
  for (float r = 1.0f; r < gh - 0.6f; r += 1.0f) {
    const float hw = hw_at(p, p->hw, p->hwt, r);
    const float k = 0.7f + 0.5f * sinf(r / gh * 3.1f);
    hf_mat bone = mat(p, p->col_bone, 1.6f * k, 2.4f, 0.45f, 0.0f, 0.2f);
    hf_cv_capsule(c, p->mx - hw * 0.95f, p->top + r * p->ppc, p->mx + hw * 0.95f, p->top + r * p->ppc,
                  (0.9f + 0.5f * k) * p->px, &bone);
  }
  hf_mat spine = mat(p, p->col_bone, 2.4f, 3.0f, 0.5f, 0.0f, 0.2f);
  band(p, p->hwb, p->hwbt, 0.5f, gh - 0.5f, -0.10f, 0.10f, &spine);
  for (int i = 0; i < 7; i++) {
    const float r = hf_cv_range(c, 1.0f, gh - 1.0f);
    const float f = hf_cv_range(c, -0.75f, 0.75f);
    float x, y;
    at(p, r, f, &x, &y);
    const float rad = hf_cv_range(c, 2.0f, 4.4f) * p->px;
    float sac_col[3];
    shade3(p->col_trim, 0.72f, sac_col);
    hf_mat sac = mat(p, sac_col, 1.0f, 3.4f, 0.6f, 0.45f, 0.25f);
    hf_cv_ellipse(c, x, y, rad, rad * 1.3f, &sac);
  }
}

// The hull's own outline, grown by `grow` canvas pixels: zero for the hull
// itself, positive for the contour. Sampled four times per row, which is fine
// enough that the smoothed curve, and not the sampling, is what the edge shows.
// `pts` must hold 2 * (HF_GRID_MAX * 4 + 10) floats; returns the point count.
static int hull_polygon(const hp *p, float grow, float *pts) {
  const int steps = p->gh * 4 + 8;
  const float cap0 = p->hw[0] * 0.62f, cap1 = p->hw[p->gh - 1] * 0.62f;
  const float nose = p->top - 3.0f * p->px - grow;
  const float tail = p->top + (float)p->gh * p->ppc + 3.0f * p->px + grow;
  int n = 0;
  pts[n * 2] = p->mx - cap0 - grow;
  pts[n * 2 + 1] = nose;
  n++;
  pts[n * 2] = p->mx + cap0 + grow;
  pts[n * 2 + 1] = nose;
  n++;
  for (int i = 0; i <= steps; i++) {
    const float r = (float)p->gh * (float)i / (float)steps;
    float x, y;
    at(p, r, 1.0f, &x, &y);
    pts[n * 2] = x + grow;
    pts[n * 2 + 1] = y;
    n++;
  }
  pts[n * 2] = p->mx + cap1 + grow;
  pts[n * 2 + 1] = tail;
  n++;
  pts[n * 2] = p->mx - cap1 - grow;
  pts[n * 2 + 1] = tail;
  n++;
  for (int i = steps; i >= 0; i--) {
    const float r = (float)p->gh * (float)i / (float)steps;
    float x, y;
    at(p, r, -1.0f, &x, &y);
    pts[n * 2] = x - grow;
    pts[n * 2 + 1] = y;
    n++;
  }
  return n;
}

// The contour: the hull's outline, grown by two sprite pixels and painted dark.
// The old painter got this by dilating the finished alpha; here it is a bigger
// shape underneath, which is the same result without a second pass over the
// pixels — and without the halo that dilation grew around a mark that had
// strayed into the margin.
static void paint_contour(hp *p, float grow) {
  float pts[2 * (8 * HF_GRID_MAX + 20)];
  const int n = hull_polygon(p, grow, pts);
  hf_mat m = mat(p, p->col_dark, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
  hf_cv_poly(&p->cv, pts, n, &m);
}

// ── palette ──────────────────────────────────────────────────────────────────

// Steel first: the reference art is grey metal with the faction's colour in the
// trim, and the old palette — which used the faction colour for the whole hull —
// is why every ship read as one flat brown shape at fighting distance.
static void palette_for(hp *p) {
  const hf_ship_design *d = p->d;
  const SDL_FColor base = hf_faction_color(d->faction);
  const SDL_FColor accent = hf_faction_accent(d->faction);
  // The faction's colour, pulled towards neutral: a hull is steel that has been
  // painted or has rusted, not a hull made of paint. The old palette used the
  // faction colour neat, which is why every ship in the game was one flat brown.
  const float lum = 0.30f * base.r + 0.55f * base.g + 0.15f * base.b;
  float tint[3];
  for (int i = 0; i < 3; i++) {
    const float b = (i == 0) ? base.r : (i == 1) ? base.g : base.b;
    tint[i] = b * 0.30f + lum * 0.70f;
  }
  // Value structure: a dark hull under lighter plates under a light bone. The
  // light has to have somewhere to go, and the seams have to have something
  // darker than both to show.
  shade3(tint, 0.44f, p->col_hull);
  p->col_plate[0] = tint[0] * 1.02f + 0.14f;
  p->col_plate[1] = tint[1] * 1.02f + 0.14f;
  p->col_plate[2] = tint[2] * 1.00f + 0.15f;
  // Second-tier panels are cooler than the first: two greys a player reads as
  // two materials, where two tints of the same brown read as one.
  p->col_plate2[0] = tint[0] * 0.72f + 0.05f;
  p->col_plate2[1] = tint[1] * 0.72f + 0.06f;
  p->col_plate2[2] = tint[2] * 0.76f + 0.09f;
  shade3(tint, 0.13f, p->col_dark);
  p->col_dark[0] = p->col_dark[0] * 0.85f + 0.012f;
  p->col_dark[1] = p->col_dark[1] * 0.85f + 0.014f;
  p->col_dark[2] = p->col_dark[2] * 0.85f + 0.020f;
  p->col_trim[0] = accent.r;
  p->col_trim[1] = accent.g;
  p->col_trim[2] = accent.b;
  p->col_bone[0] = tint[0] * 1.20f + 0.30f;
  p->col_bone[1] = tint[1] * 1.20f + 0.30f;
  p->col_bone[2] = tint[2] * 1.18f + 0.31f;
  if (d->material == HF_MAT_FLESH) {
    // Grown hulls are not grey: bone over wet tissue, and the lights are warm.
    p->col_plate[0] = 0.60f;
    p->col_plate[1] = 0.36f;
    p->col_plate[2] = 0.32f;
    p->col_plate2[0] = 0.42f;
    p->col_plate2[1] = 0.24f;
    p->col_plate2[2] = 0.23f;
    p->col_hull[0] = 0.26f;
    p->col_hull[1] = 0.13f;
    p->col_hull[2] = 0.13f;
    p->col_bone[0] = 0.84f;
    p->col_bone[1] = 0.78f;
    p->col_bone[2] = 0.66f;
    p->flesh = true;
  }
  const bool metal = d->material != HF_MAT_FLESH;
  p->col_hot[0] = 1.0f;
  p->col_hot[1] = metal ? 0.70f : 0.46f;
  p->col_hot[2] = metal ? 0.34f : 0.30f;
}

// The lighting surface, baked from the painter's own height field.
//
// Godot's hull shader lights the ship from a normal map, and until now that map
// came from the module grid: every plate at the height its *kind* implies. That
// is a description of the construction, not of the picture — it knows nothing
// about the crown of the hull, the seam between two panels of the same kind, or
// the cap of a rivet — so the light slid across the artwork instead of catching
// it, and a hull read flat however much relief was painted into it. The canvas
// has the relief in it already; this is that, handed over.
//
// Normals are encoded as colour, x and y around 0.5 in red and green, which is
// the convention the shader and the drawn hulls' own map already use.
static hf_sprite *bake_normal(const hp *p, SDL_Renderer *ren) {
  const int w = p->d->sprite_w, h = p->d->sprite_h, ss = p->ss;
  if (w <= 0 || h <= 0) return NULL;
  const size_t n = (size_t)w * (size_t)h;
  float *height = malloc(n * sizeof(float));
  uint8_t *px = malloc(n * 4);
  if (!height || !px) {
    free(height);
    free(px);
    return NULL;
  }
  // Down to sprite resolution first: a normal per canvas pixel would alias, and
  // the shader samples this about once per screen pixel anyway.
  const float inv = 1.0f / (float)(ss * ss);
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      float sum = 0.0f;
      for (int sy = 0; sy < ss; sy++) {
        const size_t row = (size_t)(y * ss + sy) * (size_t)p->cv.w;
        for (int sx = 0; sx < ss; sx++) sum += p->cv.height[row + (size_t)(x * ss + sx)];
      }
      height[(size_t)y * (size_t)w + (size_t)x] = sum * inv;
    }
  }
  // A plate stands one to three pixels off the deck, so a slope of about a half
  // turns that into a facet the light can catch without turning every seam into
  // a black line.
  const float slope = 0.55f;
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      const int xm = x > 0 ? x - 1 : x, xp = x + 1 < w ? x + 1 : x;
      const int ym = y > 0 ? y - 1 : y, yp = y + 1 < h ? y + 1 : y;
      const float hl = height[(size_t)y * w + (size_t)xm], hr = height[(size_t)y * w + (size_t)xp];
      const float hu = height[(size_t)ym * w + (size_t)x], hd = height[(size_t)yp * w + (size_t)x];
      float nx = (hl - hr) * slope, ny = (hu - hd) * slope;
      const float len = sqrtf(nx * nx + ny * ny + 1.0f);
      nx /= len;
      ny /= len;
      const float nz = 1.0f / len;
      uint8_t *o = &px[((size_t)y * w + (size_t)x) * 4];
      o[0] = (uint8_t)((nx * 0.5f + 0.5f) * 255.0f + 0.5f);
      o[1] = (uint8_t)((ny * 0.5f + 0.5f) * 255.0f + 0.5f);
      o[2] = (uint8_t)((nz * 0.5f + 0.5f) * 255.0f + 0.5f);
      // Alpha follows the hull, so a hole cut through the sprite takes its
      // normal with it and the shader has nothing to light there.
      const float cov = p->cv.cov[(size_t)(y * ss) * (size_t)p->cv.w + (size_t)(x * ss)];
      o[3] = (uint8_t)(cov * 255.0f + 0.5f);
    }
  }
  free(height);

  hf_sprite *s = hf_sprite_new(ren, w, h);
  if (!s) {
    free(px);
    return NULL;
  }
  SDL_Surface *view = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, px, w * 4);
  SDL_Surface *argb = view ? SDL_ConvertSurface(view, SDL_PIXELFORMAT_ARGB8888) : NULL;
  if (view) SDL_DestroySurface(view);
  const bool ok = argb && SDL_UpdateTexture(s->tex, NULL, argb->pixels, argb->pitch);
  if (argb) SDL_DestroySurface(argb);
  free(px);
  if (!ok) {
    hf_sprite_free(s);
    return NULL;
  }
  return s;
}

// ── entry point ──────────────────────────────────────────────────────────────

int hf_hull_paint_supersample(const hf_ship_design *d) {
  // Three canvas pixels per sprite pixel is where the bevels stop looking like
  // steps. The largest hull is a 244 x 468 sprite, and three of those is 1.0M
  // canvas pixels — the point at which the resolve pass starts to be felt in
  // the load, so above that the factor drops to two rather than the hull losing
  // its anti-aliasing altogether.
  const long px = (long)d->gw * HF_PX_PER_CELL + 2 * HF_SPRITE_MARGIN;
  const long py = (long)d->gh * HF_PX_PER_CELL + 2 * HF_SPRITE_MARGIN;
  return (px * py * 9 <= 1100000L) ? 3 : 2;
}

bool hf_hull_paint(hf_ship_design *d, SDL_Renderer *ren) {
  if (!d || !ren || d->gw <= 0 || d->gh <= 0 || d->n_mods <= 0) return false;

  hp p;
  memset(&p, 0, sizeof p);
  p.d = d;
  p.ss = hf_hull_paint_supersample(d);
  p.px = (float)p.ss;
  p.ppc = (float)HF_PX_PER_CELL * p.px;
  p.gh = d->gh;
  p.mx = ((float)HF_SPRITE_MARGIN + (float)d->gw * 0.5f * (float)HF_PX_PER_CELL) * p.px;
  p.top = (float)HF_SPRITE_MARGIN * p.px;

  const int cw = d->sprite_w * p.ss, ch = d->sprite_h * p.ss;
  if (!hf_cv_init(&p.cv, cw, ch)) return false;
  p.cv.rng = (uint32_t)(d->seed ^ (d->seed >> 32)) | 1u;

  p.hw = malloc((size_t)p.gh * sizeof(float));
  p.hwt = malloc((size_t)p.gh * sizeof(float));
  p.hwb = malloc((size_t)p.gh * sizeof(float));
  p.hwbt = malloc((size_t)p.gh * sizeof(float));
  if (!p.hw || !p.hwt || !p.hwb || !p.hwbt) {
    free(p.hw);
    free(p.hwt);
    free(p.hwb);
    free(p.hwbt);
    hf_cv_free(&p.cv);
    return false;
  }
  for (int j = 0; j < p.gh; j++) {
    // A half pixel of outward bias: the smoothed curve cuts the corner between
    // two rows by a fraction of a pixel, and the art must still cover every cell
    // the damage model can erase.
    p.hw[j] = (d->halfw[j] * (float)HF_PX_PER_CELL + 0.6f) * p.px;
    p.hwb[j] = (d->halfw_base[j] * (float)HF_PX_PER_CELL + 0.6f) * p.px;
    if (p.hwb[j] > p.hw[j]) p.hwb[j] = p.hw[j];
  }
  fc_tangents(p.hw, p.gh, p.hwt);
  fc_tangents(p.hwb, p.gh, p.hwbt);

  palette_for(&p);

  // 1. The contour, then the hull under the plating: the dark surface the plates
  // sit on, and what shows through every seam.
  paint_contour(&p, 3.0f * p.px);
  {
    float pts[2 * (8 * HF_GRID_MAX + 20)];
    const int n = hull_polygon(&p, 0.0f, pts);
    // The crown of the hull: a few pixels of lift, rolled off over a width that
    // follows the beam. This is the section of an armoured hull and the reason a
    // flat-shaded silhouette never looked like one — everything painted on top
    // sits on a surface that already curves away at its edges, so the same panel
    // is lit differently near the edge than on the centre line without anyone
    // drawing a gradient.
    //
    // The roll is proportional, not fixed. At a flat seven pixels a frigate read
    // as a rounded hull and a capital — four times the beam — read as a box: the
    // curve was there, and it was a sixteenth of the way across the ship, which
    // is invisible. A quarter of the half-width, floored and capped, gives every
    // class the same rounded section.
    const float beam = p.hw[p.gh / 2];
    float roll = beam * 0.26f;
    if (roll < 5.0f) roll = 5.0f;
    if (roll > 22.0f) roll = 22.0f;
    hf_mat hull_mat = mat(&p, p.col_hull, 3.2f, roll, 0.16f, 0.0f, 0.25f);
    hf_cv_poly(&p.cv, pts, n, &hull_mat);
  }

  // 2. Structure, then skin, then everything that sits on top of it.
  //
  // `HF_PAINT_SKIP` takes any of the letters below and leaves those passes out.
  // It exists because art is judged by looking at it, and when a hull comes out
  // as a mess the only way to find out which pass made the mess is to leave that
  // pass out and look again. It changes nothing unless it is set.
  const char *skip = getenv("HF_PAINT_SKIP");
  const bool no = skip && strstr(skip, "!") != NULL; // "!" skips everything named
  const bool on = !no;
#define HF_PASS(letter, call)                                                                                          \
  do {                                                                                                                 \
    const bool named = skip && strchr(skip, (letter)) != NULL;                                                         \
    if (named ? no : on) {                                                                                             \
      call;                                                                                                            \
    }                                                                                                                  \
  } while (0)

  HF_PASS('p', paint_plating(&p));
  HF_PASS('s', paint_spine(&p));
  if (p.flesh) {
    HF_PASS('f', paint_flesh(&p));
    HF_PASS('u', paint_growths(&p));
  } else {
    if (!skip || !strchr(skip, 'm')) {
      for (int i = 0; i < d->n_mods; i++) paint_module(&p, &d->mods[i]);
    }
  }
  HF_PASS('a', paint_archetype(&p));
  if (d->mark != HF_MARK_NONE) HF_PASS('k', paint_mark(&p));
  if (!p.flesh) HF_PASS('g', paint_greebles(&p));
  if (!p.flesh) HF_PASS('u', paint_furniture(&p));
  HF_PASS('i', paint_insignia(&p));
  HF_PASS('w', paint_wear(&p));
  HF_PASS('l', paint_lights(&p));
#undef HF_PASS

  // 3. Light it, filter it, hand it to a sprite.
  uint8_t *rgba = malloc((size_t)d->sprite_w * (size_t)d->sprite_h * 4);
  if (!rgba) {
    free(p.hw);
    free(p.hwt);
    free(p.hwb);
    free(p.hwbt);
    hf_cv_free(&p.cv);
    return false;
  }
  int ow = 0, oh = 0;
  hf_cv_resolve(&p.cv, p.ss, rgba, &ow, &oh);
  // The lighting surface is derived from the canvas, so it has to be baked
  // before the canvas goes away — the first version of this file freed it first
  // and the very next run of the self-tests died in a heap that was no longer
  // there.
  hf_sprite *normal = d->normal ? NULL : bake_normal(&p, ren);
  free(p.hw);
  free(p.hwt);
  free(p.hwb);
  free(p.hwbt);
  hf_cv_free(&p.cv);

  if (ow != d->sprite_w || oh != d->sprite_h) {
    free(rgba);
    if (normal) hf_sprite_free(normal);
    return false;
  }
  hf_sprite *s = hf_sprite_new(ren, d->sprite_w, d->sprite_h);
  if (!s) {
    free(rgba);
    if (normal) hf_sprite_free(normal);
    return false;
  }
  // hf_sprite_new allocates an ARGB8888 texture, which on a little-endian
  // machine is B,G,R,A in memory — and the canvas resolves to R,G,B,A, the order
  // a PNG and Godot both want. Handing the buffer straight to SDL_UpdateTexture
  // therefore swaps red and blue: the first run of this painter came out with
  // rust-coloured pirate hulls rendered a cold steel blue, and the simulation
  // side of it (read_sprite_argb, which the damage model cuts holes with) was
  // wrong in the same silent way. One conversion, in one place.
  SDL_Surface *view = SDL_CreateSurfaceFrom(d->sprite_w, d->sprite_h, SDL_PIXELFORMAT_RGBA32, rgba,
                                            d->sprite_w * 4);
  SDL_Surface *argb = view ? SDL_ConvertSurface(view, SDL_PIXELFORMAT_ARGB8888) : NULL;
  if (view) SDL_DestroySurface(view);
  const bool ok = argb && SDL_UpdateTexture(s->tex, NULL, argb->pixels, argb->pitch);
  if (argb) SDL_DestroySurface(argb);
  free(rgba);
  if (!ok) {
    hf_sprite_free(s);
    if (normal) hf_sprite_free(normal);
    return false;
  }
  d->sprite = s;
  if (normal) d->normal = normal;
  return true;
}
