// paint.h — an anti-aliased canvas with a height field, and one lighting pass.
//
// The hull painter used to be a stack of `hf_fill_rect` calls: every plate, seam
// and rivet was an axis-aligned integer rectangle one or two pixels wide. That
// is pixel art by construction — no curve, no anti-aliasing, no shading that
// follows the form — and at the size a ship is drawn on screen it reads as a
// lump of blocks.
//
// The fix is not more rectangles. It is to separate *what the hull is made of*
// from *how it is lit*, and to let the second part do the work:
//
//   1. Shapes are stamped onto three float buffers — colour, height, emission —
//      through signed distances, so every edge has sub-pixel coverage and every
//      plate has a rolled edge instead of a step.
//   2. Nothing is lit while it is drawn. Depth is drawn first.
//   3. One resolve pass derives surface normals from the height field, adds
//      ambient occlusion from the same field at three scales, casts a shadow
//      along the key light, and writes a box-filtered result.
//
// A raised plate is therefore *lit as a raised plate* without anyone writing a
// highlight: the bevel is in the height field and the light finds it. That is
// the whole difference between drawing a picture of a hull and rendering one.
//
// The canvas works in its own pixels, which are `ss` times finer than the
// sprite it resolves to. Shape coordinates and lifts are both canvas pixels, so
// a caller paints in the space it measures in and passes the same `ss` to
// hf_cv_resolve. Nothing here touches the simulation: this file is called from
// the art bake, which has its own RNG stream.
#ifndef HF_PAINT_H
#define HF_PAINT_H

#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>

// What a shape is made of.
typedef struct {
  float r, g, b;
  // How far the shape stands off the surface beneath it, in canvas pixels.
  // Negative sinks it: a groove, a bay, a vent. The height stacks, so a plate
  // on a plate on a plate is three lifts and the light shows all three steps.
  float lift;
  // Pixels of roll-over at the shape's edge. 0 is a hard step, which the light
  // draws as a cut edge; larger values round it off like a rolled plate.
  float bevel;
  float shine; // 0 matte .. 1 mirror
  float glow;  // 0..1 share of the colour that is emitted rather than lit
  float grain; // 0..1 tone variation, per shape, deterministic
  // 1 for a surface, less for something laid over one: rust, soot, a scorch
  // mark, a plate that was replaced from another ship. A stain has no height of
  // its own, so it changes the colour of the surface without moving it.
  float opacity;
} hf_mat;

typedef struct {
  int w, h;
  float *albedo; // 3 per pixel, straight
  float *height; // 1 per pixel
  float *glow;   // 3 per pixel, already multiplied by strength
  float *cov;    // 1 per pixel, silhouette coverage
  uint32_t rng;
} hf_canvas;

bool hf_cv_init(hf_canvas *c, int w, int h);
void hf_cv_free(hf_canvas *c);

// Deterministic per-canvas noise, for the grain and for greeble placement. The
// painter's own stream: nothing here can move the simulation's.
float hf_cv_rand(hf_canvas *c);
float hf_cv_range(hf_canvas *c, float lo, float hi);

// ── shapes ───────────────────────────────────────────────────────────────────
//
// Every one of these is a signed distance evaluated over the shape's own
// bounding box, so cost follows the area painted rather than the size of the
// canvas. Coordinates are canvas pixels, y down, the same as the sprite.
void hf_cv_poly(hf_canvas *c, const float *xy, int n, const hf_mat *m);
void hf_cv_capsule(hf_canvas *c, float x0, float y0, float x1, float y1, float r, const hf_mat *m);
void hf_cv_ellipse(hf_canvas *c, float cx, float cy, float rx, float ry, const hf_mat *m);
// A rounded rectangle: `round` is the corner radius, 0 for square corners.
void hf_cv_box(hf_canvas *c, float cx, float cy, float hw, float hh, float round, const hf_mat *m);
// An annulus sector: engines, rings, hatch collars. Angles in radians.
void hf_cv_arc(hf_canvas *c, float cx, float cy, float r0, float r1, float a0, float a1, const hf_mat *m);
// A groove along a segment: lowers the surface, and is the only shape whose
// lift is not read from the material.
void hf_cv_groove(hf_canvas *c, float x0, float y0, float x1, float y1, float width, float depth);

// ── resolve ──────────────────────────────────────────────────────────────────
//
// Lights the height field, box-filters by `ss` and writes straight-alpha RGBA8
// into `out`, which must hold (w/ss) * (h/ss) * 4 bytes. The sprite size is
// written to `out_w`/`out_h` when they are not NULL.
void hf_cv_resolve(const hf_canvas *c, int ss, uint8_t *out, int *out_w, int *out_h);

#endif // HF_PAINT_H
