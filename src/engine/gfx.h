// gfx.h — the drawing layer: gradient polygons, baked sprites, the HUD plate.
//
// The whole visual identity of this game rests on one primitive: a convex
// polygon filled by a triangle fan whose vertices carry their own colours.
// That single call produces the smooth, painted, per-vertex-lit hulls that
// read as StarSector, and it is why the art can be generated instead of
// drawn. Everything else here is scaffolding around it.
#ifndef HF_GFX_H
#define HF_GFX_H

#include <SDL3/SDL.h>
#include <stdbool.h>

#include "font.h"

// ── palette ──────────────────────────────────────────────────────────────────
// Warm amber interface over cold space, with the shield cyan and damage red
// carrying all the meaning the HUD needs at a glance.
#define HF_AMBER     255, 176, 64
#define HF_AMBER_DIM 150, 96, 32
#define HF_CYAN       96, 224, 255
#define HF_RED        232, 72, 56
#define HF_GREEN      120, 230, 140
#define HF_STEEL      168, 176, 190
#define HF_WHITE      236, 240, 248

// Compound literals rather than brace initialisers, so a palette entry can be
// passed straight to a function as well as assigned to a variable.
#define HF_AMBER_F     ((SDL_FColor){1.000f, 0.690f, 0.251f, 1.0f})
#define HF_AMBER_DIM_F ((SDL_FColor){0.588f, 0.376f, 0.125f, 1.0f})
#define HF_CYAN_F      ((SDL_FColor){0.376f, 0.878f, 1.000f, 1.0f})
#define HF_RED_F       ((SDL_FColor){0.910f, 0.282f, 0.220f, 1.0f})
#define HF_GREEN_F     ((SDL_FColor){0.470f, 0.902f, 0.549f, 1.0f})
#define HF_WHITE_F     ((SDL_FColor){0.925f, 0.941f, 0.973f, 1.0f})

SDL_FColor hf_rgb(int r, int g, int b);
SDL_FColor hf_rgba(int r, int g, int b, int a);
// Scales RGB, keeps alpha — for making a dim variant of a colour inline.
SDL_FColor hf_shade(SDL_FColor c, float k);
SDL_FColor hf_with_alpha(SDL_FColor c, float a);

// ── context ──────────────────────────────────────────────────────────────────
typedef struct {
  SDL_Window *win;
  SDL_Renderer *ren;
  int w, h;
  bool headless;
  hf_font *font;     // scale 1 — dense readouts
  hf_font *font_big; // scale 2 — titles and card headers

  // Post-processing. SDL_Renderer has no shaders, so the glow is assembled the
  // long way: the world is drawn into a texture, that texture is downsampled
  // twice, and the small copies are added back over the original. Downsampling
  // is the blur — averaging bright pixels spreads them — and additive blending
  // is the threshold, because black contributes nothing to an addition.
  SDL_Texture *scene;
  SDL_Texture *bloom[2];
  int bloom_w[2], bloom_h[2];
  bool post_ready;
  float bloom_amount;
} hf_gfx;

// Post-processing, in three calls.
//
//   hf_gfx_post_init   once, after the renderer exists
//   hf_gfx_scene_begin before the world is drawn
//   hf_gfx_scene_end   after it, which composites world + glow to the screen
//
// Everything drawn between begin and end is world; everything drawn after end
// is interface, and must not bloom — a HUD that glows is a HUD that is hard to
// read.
bool hf_gfx_post_init(hf_gfx *g);
void hf_gfx_scene_begin(hf_gfx *g);
void hf_gfx_scene_end(hf_gfx *g);
void hf_gfx_post_free(hf_gfx *g);
// 0 disables the glow entirely, which is what the benchmarks want.
void hf_gfx_set_bloom(hf_gfx *g, float amount);

// `headless` forces the dummy video driver, which still gives us the software
// renderer and therefore real pixels to save. Must be decided before SDL_Init,
// which is why it is a parameter here rather than a later call.
bool hf_gfx_init(hf_gfx *g, const char *title, int w, int h, bool headless);
void hf_gfx_free(hf_gfx *g);

// The renderer SDL actually gave us — "software" headless, "opengl" on the
// desktop. Reported wherever a measurement is printed, because a frame time
// means nothing without knowing which one produced it.
const char *hf_gfx_render_driver(const hf_gfx *g);

void hf_gfx_begin(hf_gfx *g, SDL_FColor clear);
void hf_gfx_end(hf_gfx *g);

// Reads the backbuffer and writes it as a PNG. The verification loop depends
// on this being the exact framebuffer, not a re-render or an approximation.
bool hf_gfx_screenshot(hf_gfx *g, const char *path);

// ── primitives ───────────────────────────────────────────────────────────────
void hf_blend(SDL_Renderer *ren, SDL_BlendMode mode);
void hf_fill_rect(SDL_Renderer *ren, SDL_FRect r, SDL_FColor c);
void hf_rect_outline(SDL_Renderer *ren, SDL_FRect r, float thickness, SDL_FColor c);
void hf_line(SDL_Renderer *ren, float x0, float y0, float x1, float y1, SDL_FColor c);

// A convex polygon lit from its centre outwards. `pts` must wind
// consistently — the fan has no idea about concavity, so callers compose
// complex hulls from several convex pieces rather than feeding in a
// complicated outline. Colours are interpolated across each triangle.
void hf_fan(SDL_Renderer *ren, const SDL_FPoint *pts, const SDL_FColor *cols, int n, SDL_FColor center);

// Same, but with the gradient hub placed explicitly instead of at the
// centroid. This is what turns a round blob into a directional cone — an
// engine plume rather than a lamp.
void hf_fan_at(SDL_Renderer *ren, SDL_FPoint hub, SDL_FColor hub_col, const SDL_FPoint *pts, const SDL_FColor *cols,
               int n);

// Convex polygon with one flat colour — the outline and detail workhorse.
void hf_poly_flat(SDL_Renderer *ren, const SDL_FPoint *pts, int n, SDL_FColor c);

// Four-corner gradient rectangle. With additive blending this is the nebula,
// the engine flame, and the explosion flash.
void hf_grad_rect(SDL_Renderer *ren, SDL_FRect r, SDL_FColor tl, SDL_FColor tr, SDL_FColor br, SDL_FColor bl);

// The StarSector-ish HUD plate: translucent dark fill, amber hairline border,
// and corner ticks.
void hf_panel(SDL_Renderer *ren, SDL_FRect r, SDL_FColor fill, SDL_FColor border);

// ── procedural art primitives ────────────────────────────────────────────────
// Shared by the hull generator and the scene renderer, so that a ship and the
// light around it are drawn with the same hand.

// A soft radial falloff. Additively blended this is a nebula, an engine flame
// or an explosion; the segment count controls how round it looks.
void hf_blob(SDL_Renderer *ren, float cx, float cy, float r, SDL_FColor core, SDL_FColor edge, int seg);

// A convex or star-shaped polygon filled by a fan lit from `lx, ly` (a
// direction, not a position). Vertices facing the light brighten and vertices
// turned away darken, which is what makes a flat polygon read as a solid hull.
void hf_lit_poly(SDL_Renderer *ren, const SDL_FPoint *pts, int n, SDL_FColor base, float lx, float ly);

// An engine plume: a bright hub at the nozzle mouth with a transparent
// elliptical ring pushed along (ax, ay). Aiming the hub is what separates this
// from a round glow — the falloff follows the thrust axis.
void hf_plume(SDL_Renderer *ren, float hx, float hy, float ax, float ay, float len, float half_width,
              SDL_FColor core, int seg);

// A horizontal bar with a 1px frame — hull, armour, shields, flux, XP.
void hf_bar(SDL_Renderer *ren, SDL_FRect r, float frac, SDL_FColor fill, SDL_FColor frame);

// ── baked sprites ────────────────────────────────────────────────────────────
// Procedural art is expensive to draw but never changes, so a hull is
// rendered once into its own texture and then blitted. This is also the
// mechanism the destruction model will use: a ship bakes, damage edits the
// baked pixels, and detached chunks get baked into little sprites of their own.
typedef struct {
  SDL_Texture *tex;
  int w, h;
  // The surface this sprite was made from, when it was made from one, and not
  // owned — the caller keeps it alive exactly as it did before. hf_png_load and
  // the debris cutter both hand in pixels that already exist, and reading those
  // back out of the texture afterwards is both unnecessary and, for a texture
  // that was created from a surface rather than rendered into, wrong: the
  // readback returns noise, and a hull covered in noise is what the drawn
  // enemies looked like.
  SDL_Surface *src;
} hf_sprite;

hf_sprite *hf_sprite_new(SDL_Renderer *ren, int w, int h);
// Wraps an existing surface's pixels in a sprite. This is how a piece is cut
// out of a larger baked hull when it breaks off: the pixels already exist, and
// copying them is cheaper and exact.
hf_sprite *hf_sprite_from_surface(SDL_Renderer *ren, SDL_Surface *surf);
void hf_sprite_free(hf_sprite *s);
// Redirects drawing into the sprite, clearing it to transparent first.
void hf_sprite_begin(SDL_Renderer *ren, hf_sprite *s);
// Redirects drawing into the sprite but keeps what is already there. Needed
// when a sprite is built in passes — trace the silhouette, then cut holes in
// it — which is exactly what damaged artwork requires.
void hf_sprite_resume(SDL_Renderer *ren, hf_sprite *s);
void hf_sprite_end(SDL_Renderer *ren);

// Grows a hard contour outwards from the baked silhouette by dilating the
// alpha mask. Doing it as a post-process on the finished sprite rather than as
// geometry means it hugs any shape, concave or not — and, critically, it will
// trace the jagged holes that weapon fire tears into a hull for free.
bool hf_sprite_outline(SDL_Renderer *ren, hf_sprite *s, SDL_FColor color, int thickness);

// Draws centred on (cx, cy), rotated about that point. `tint` multiplies the
// baked colours; use HF_WHITE_F for an unmodified blit.
void hf_sprite_draw(SDL_Renderer *ren, const hf_sprite *s, float cx, float cy, float rot_deg, float scale,
                    SDL_FColor tint);

#endif // HF_GFX_H
