// font.h — the bitmap font behind every piece of HUD text.
//
// SDL3_ttf is not installed here, and honestly it would be the wrong tool:
// StarSector's interface is a crisp pixel monospace, which is exactly what a
// hand-authored bitmap gives us and exactly what a hinted vector font does
// not. Glyphs are drawn as ASCII art in font.c so they can be read and edited
// as text.
#ifndef HF_FONT_H
#define HF_FONT_H

#include <SDL3/SDL.h>

#define HF_GLYPH_W 5
#define HF_GLYPH_H 7

typedef struct hf_font hf_font;

// Bakes the atlas at an integer scale. Fractional scales are refused: they
// would blur the glyph edges, and a blurry HUD reads as a bug.
hf_font *hf_font_bake(SDL_Renderer *ren, int scale);
void     hf_font_free(hf_font *f);

int hf_font_advance(const hf_font *f);
int hf_font_height(const hf_font *f);
int hf_text_width(const hf_font *f, const char *s);

// Draws with the glyph's top-left at (x, y). Coordinates are rounded before
// rasterising, so text stays pixel-aligned.
void hf_text(SDL_Renderer *ren, const hf_font *f, float x, float y, const char *s, SDL_FColor color);
void hf_text_fmt(SDL_Renderer *ren, const hf_font *f, float x, float y, SDL_FColor color, const char *fmt, ...);

// Right edge at `x` / centred on `x` — the two alignments a corner HUD needs.
void hf_text_right(SDL_Renderer *ren, const hf_font *f, float x, float y, const char *s, SDL_FColor color);
void hf_text_center(SDL_Renderer *ren, const hf_font *f, float x, float y, const char *s, SDL_FColor color);

// Drops text onto a dark plate — the standard trick for keeping HUD legible
// over a moving starfield.
void hf_text_plate(SDL_Renderer *ren, const hf_font *f, float x, float y, const char *s, SDL_FColor color);

#endif // HF_FONT_H
