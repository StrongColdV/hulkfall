// font.c — a 5x7 monospace font authored as ASCII art.
//
// One source line per glyph row, '#' for ink. Readable, diffable, and
// editable without any tooling — regenerate nothing, retype the glyph.
#include "font.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

// Printable ASCII, 32..126. Each glyph is exactly HF_GLYPH_H rows of
// HF_GLYPH_W columns; the compiler does not check that, so the bake routine
// validates the shape and refuses to run on a malformed table.
static const char *const GLYPHS[95][HF_GLYPH_H] = {
  /* ' ' */ {".....", ".....", ".....", ".....", ".....", ".....", "....."},
  /* '!' */ {"..#..", "..#..", "..#..", "..#..", "..#..", ".....", "..#.."},
  /* '"' */ {".#.#.", ".#.#.", ".....", ".....", ".....", ".....", "....."},
  /* '#' */ {".#.#.", ".#.#.", "#####", ".#.#.", "#####", ".#.#.", ".#.#."},
  /* '$' */ {"..#..", ".####", "#.#..", ".###.", "..#.#", "####.", "..#.."},
  /* '%' */ {"##..#", "##..#", "...#.", "..#..", ".#...", "#..##", "#..##"},
  /* '&' */ {".##..", "#..#.", "#.#..", ".#...", "#.#.#", "#..#.", ".##.#"},
  /* '\'' */ {"..#..", "..#..", ".....", ".....", ".....", ".....", "....."},
  /* '(' */ {"...#.", "..#..", ".#...", ".#...", ".#...", "..#..", "...#."},
  /* ')' */ {".#...", "..#..", "...#.", "...#.", "...#.", "..#..", ".#..."},
  /* '*' */ {".....", "#.#.#", ".###.", "#####", ".###.", "#.#.#", "....."},
  /* '+' */ {".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."},
  /* ',' */ {".....", ".....", ".....", ".....", "..##.", "..#..", ".#..."},
  /* '-' */ {".....", ".....", ".....", "#####", ".....", ".....", "....."},
  /* '.' */ {".....", ".....", ".....", ".....", ".....", ".##..", ".##.."},
  /* '/' */ {"....#", "...#.", "...#.", "..#..", ".#...", ".#...", "#...."},
  /* '0' */ {".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."},
  /* '1' */ {"..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."},
  /* '2' */ {".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"},
  /* '3' */ {"#####", "...#.", "..#..", "...#.", "....#", "#...#", ".###."},
  /* '4' */ {"...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."},
  /* '5' */ {"#####", "#....", "####.", "....#", "....#", "#...#", ".###."},
  /* '6' */ {"..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###."},
  /* '7' */ {"#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."},
  /* '8' */ {".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."},
  /* '9' */ {".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.."},
  /* ':' */ {".....", ".##..", ".##..", ".....", ".##..", ".##..", "....."},
  /* ';' */ {".....", ".##..", ".##..", ".....", ".##..", "..#..", ".#..."},
  /* '<' */ {"...#.", "..#..", ".#...", "#....", ".#...", "..#..", "...#."},
  /* '=' */ {".....", ".....", "#####", ".....", "#####", ".....", "....."},
  /* '>' */ {".#...", "..#..", "...#.", "....#", "...#.", "..#..", ".#..."},
  /* '?' */ {".###.", "#...#", "....#", "...#.", "..#..", ".....", "..#.."},
  /* '@' */ {".###.", "#...#", "#.###", "#.#.#", "#.###", "#....", ".###."},
  /* 'A' */ {"..#..", ".#.#.", "#...#", "#...#", "#####", "#...#", "#...#"},
  /* 'B' */ {"####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."},
  /* 'C' */ {".###.", "#...#", "#....", "#....", "#....", "#...#", ".###."},
  /* 'D' */ {"###..", "#..#.", "#...#", "#...#", "#...#", "#..#.", "###.."},
  /* 'E' */ {"#####", "#....", "#....", "####.", "#....", "#....", "#####"},
  /* 'F' */ {"#####", "#....", "#....", "####.", "#....", "#....", "#...."},
  /* 'G' */ {".###.", "#...#", "#....", "#.###", "#...#", "#...#", ".####"},
  /* 'H' */ {"#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"},
  /* 'I' */ {".###.", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."},
  /* 'J' */ {"..###", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."},
  /* 'K' */ {"#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"},
  /* 'L' */ {"#....", "#....", "#....", "#....", "#....", "#....", "#####"},
  /* 'M' */ {"#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"},
  /* 'N' */ {"#...#", "#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#"},
  /* 'O' */ {".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."},
  /* 'P' */ {"####.", "#...#", "#...#", "####.", "#....", "#....", "#...."},
  /* 'Q' */ {".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"},
  /* 'R' */ {"####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"},
  /* 'S' */ {".####", "#....", "#....", ".###.", "....#", "....#", "####."},
  /* 'T' */ {"#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."},
  /* 'U' */ {"#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."},
  /* 'V' */ {"#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."},
  /* 'W' */ {"#...#", "#...#", "#...#", "#.#.#", "#.#.#", "##.##", "#...#"},
  /* 'X' */ {"#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"},
  /* 'Y' */ {"#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."},
  /* 'Z' */ {"#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"},
  /* '[' */ {".###.", ".#...", ".#...", ".#...", ".#...", ".#...", ".###."},
  /* '\\' */ {"#....", ".#...", ".#...", "..#..", "...#.", "...#.", "....#"},
  /* ']' */ {".###.", "...#.", "...#.", "...#.", "...#.", "...#.", ".###."},
  /* '^' */ {"..#..", ".#.#.", "#...#", ".....", ".....", ".....", "....."},
  /* '_' */ {".....", ".....", ".....", ".....", ".....", ".....", "#####"},
  /* '`' */ {".#...", "..#..", ".....", ".....", ".....", ".....", "....."},
  /* 'a' */ {".....", ".....", ".###.", "....#", ".####", "#...#", ".####"},
  /* 'b' */ {"#....", "#....", "####.", "#...#", "#...#", "#...#", "####."},
  /* 'c' */ {".....", ".....", ".###.", "#....", "#....", "#...#", ".###."},
  /* 'd' */ {"....#", "....#", ".####", "#...#", "#...#", "#...#", ".####"},
  /* 'e' */ {".....", ".....", ".###.", "#...#", "#####", "#....", ".###."},
  /* 'f' */ {"..##.", ".#...", ".#...", "####.", ".#...", ".#...", ".#..."},
  /* 'g' */ {".....", ".####", "#...#", "#...#", ".####", "....#", ".###."},
  /* 'h' */ {"#....", "#....", "####.", "#...#", "#...#", "#...#", "#...#"},
  /* 'i' */ {"..#..", ".....", ".##..", "..#..", "..#..", "..#..", ".###."},
  /* 'j' */ {"...#.", ".....", "..##.", "...#.", "...#.", "#..#.", ".##.."},
  /* 'k' */ {"#....", "#....", "#..#.", "#.#..", "##...", "#.#..", "#..#."},
  /* 'l' */ {".##..", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."},
  /* 'm' */ {".....", ".....", "##.#.", "#.#.#", "#.#.#", "#.#.#", "#...#"},
  /* 'n' */ {".....", ".....", "####.", "#...#", "#...#", "#...#", "#...#"},
  /* 'o' */ {".....", ".....", ".###.", "#...#", "#...#", "#...#", ".###."},
  /* 'p' */ {".....", "####.", "#...#", "#...#", "####.", "#....", "#...."},
  /* 'q' */ {".....", ".####", "#...#", "#...#", ".####", "....#", "....#"},
  /* 'r' */ {".....", ".....", "#.##.", "##...", "#....", "#....", "#...."},
  /* 's' */ {".....", ".....", ".####", "#....", ".###.", "....#", "####."},
  /* 't' */ {".#...", ".#...", "####.", ".#...", ".#...", ".#..#", "..##."},
  /* 'u' */ {".....", ".....", "#...#", "#...#", "#...#", "#..##", ".##.#"},
  /* 'v' */ {".....", ".....", "#...#", "#...#", "#...#", ".#.#.", "..#.."},
  /* 'w' */ {".....", ".....", "#...#", "#.#.#", "#.#.#", "#.#.#", ".#.#."},
  /* 'x' */ {".....", ".....", "#...#", ".#.#.", "..#..", ".#.#.", "#...#"},
  /* 'y' */ {".....", "#...#", "#...#", "#...#", ".####", "....#", ".###."},
  /* 'z' */ {".....", ".....", "#####", "...#.", "..#..", ".#...", "#####"},
  /* '{' */ {"...##", "..#..", "..#..", ".#...", "..#..", "..#..", "...##"},
  /* '|' */ {"..#..", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."},
  /* '}' */ {"##...", "..#..", "..#..", "...#.", "..#..", "..#..", "##..."},
  /* '~' */ {".....", ".....", ".##.#", "#..#.", ".....", ".....", "....."},
};

#define HF_FONT_COLS 16
#define HF_FONT_ROWS 6
#define HF_FONT_PAD 1
#define HF_GLYPH_COUNT 95

struct hf_font {
  SDL_Texture *atlas;
  int scale;
  int cell_w, cell_h;
  int first, last;
};

// Every row of every glyph must be exactly HF_GLYPH_W wide. A typo here would
// otherwise show up as a mysterious clipped letter much later.
static bool font_table_is_well_formed(void) {
  for (int g = 0; g < HF_GLYPH_COUNT; g++) {
    for (int row = 0; row < HF_GLYPH_H; row++) {
      if (strlen(GLYPHS[g][row]) != HF_GLYPH_W) {
        fprintf(stderr, "hulkfall: font: glyph %d row %d is %zu wide, expected %d\n", g + 32, row,
                strlen(GLYPHS[g][row]), HF_GLYPH_W);
        return false;
      }
    }
  }
  return true;
}

hf_font *hf_font_bake(SDL_Renderer *ren, int scale) {
  if (!ren) return NULL;
  if (scale < 1) scale = 1;
  if (!font_table_is_well_formed()) return NULL;

  hf_font *f = SDL_calloc(1, sizeof *f);
  if (!f) return NULL;

  f->scale = scale;
  f->cell_w = HF_GLYPH_W * scale + 2 * HF_FONT_PAD;
  f->cell_h = HF_GLYPH_H * scale + 2 * HF_FONT_PAD;
  f->first = 32;
  f->last = 126;

  const int atlas_w = HF_FONT_COLS * f->cell_w;
  const int atlas_h = HF_FONT_ROWS * f->cell_h;

  // Bake into a render target: one texture, one draw call per glyph later.
  SDL_Texture *atlas = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, atlas_w, atlas_h);
  if (!atlas) {
    fprintf(stderr, "hulkfall: font: atlas texture failed: %s\n", SDL_GetError());
    SDL_free(f);
    return NULL;
  }
  SDL_SetTextureBlendMode(atlas, SDL_BLENDMODE_BLEND);
  // Nearest sampling is what keeps the glyphs from smearing at scale > 1.
  SDL_SetTextureScaleMode(atlas, SDL_SCALEMODE_NEAREST);

  SDL_Texture *prev = SDL_GetRenderTarget(ren);
  if (!SDL_SetRenderTarget(ren, atlas)) {
    fprintf(stderr, "hulkfall: font: cannot target atlas: %s\n", SDL_GetError());
    SDL_DestroyTexture(atlas);
    SDL_free(f);
    return NULL;
  }

  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(ren, 0, 0, 0, 0);
  SDL_RenderClear(ren);

  SDL_SetRenderDrawColor(ren, 255, 255, 255, 255);
  for (int g = 0; g < HF_GLYPH_COUNT; g++) {
    const int cx = (g % HF_FONT_COLS) * f->cell_w + HF_FONT_PAD;
    const int cy = (g / HF_FONT_COLS) * f->cell_h + HF_FONT_PAD;
    for (int row = 0; row < HF_GLYPH_H; row++) {
      const char *line = GLYPHS[g][row];
      for (int col = 0; col < HF_GLYPH_W; col++) {
        if (line[col] != '#') continue;
        SDL_FRect px = {(float)(cx + col * scale), (float)(cy + row * scale), (float)scale, (float)scale};
        SDL_RenderFillRect(ren, &px);
      }
    }
  }

  SDL_SetRenderTarget(ren, prev);
  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);

  f->atlas = atlas;
  return f;
}

void hf_font_free(hf_font *f) {
  if (!f) return;
  if (f->atlas) SDL_DestroyTexture(f->atlas);
  SDL_free(f);
}

int hf_font_advance(const hf_font *f) { return f ? (HF_GLYPH_W + 1) * f->scale : 0; }
int hf_font_height(const hf_font *f) { return f ? HF_GLYPH_H * f->scale : 0; }

int hf_text_width(const hf_font *f, const char *s) {
  if (!f || !s) return 0;
  int n = (int)strlen(s);
  if (n == 0) return 0;
  // The last glyph carries no trailing tracking, which is what makes a run of
  // text align exactly with a box drawn around it.
  return n * hf_font_advance(f) - f->scale;
}

// Draws one string, one glyph quad at a time, straight from the atlas.
static void draw_run(SDL_Renderer *ren, const hf_font *f, float x, float y, const char *s, SDL_FColor c) {
  const int ix = (int)(x + 0.5f);
  const int iy = (int)(y + 0.5f);
  SDL_SetTextureColorModFloat(f->atlas, c.r, c.g, c.b);
  SDL_SetTextureAlphaModFloat(f->atlas, c.a);

  SDL_FRect dst = {(float)ix, (float)iy, (float)(HF_GLYPH_W * f->scale), (float)(HF_GLYPH_H * f->scale)};
  for (const char *p = s; *p; p++) {
    unsigned char ch = (unsigned char)*p;
    if (ch < f->first || ch > f->last) ch = '?';
    if (ch != ' ') {
      const int g = ch - f->first;
      SDL_FRect src = {(float)((g % HF_FONT_COLS) * f->cell_w + HF_FONT_PAD),
                       (float)((g / HF_FONT_COLS) * f->cell_h + HF_FONT_PAD),
                       (float)(HF_GLYPH_W * f->scale), (float)(HF_GLYPH_H * f->scale)};
      SDL_RenderTexture(ren, f->atlas, &src, &dst);
    }
    dst.x += (float)hf_font_advance(f);
  }

  SDL_SetTextureColorModFloat(f->atlas, 1.0f, 1.0f, 1.0f);
  SDL_SetTextureAlphaModFloat(f->atlas, 1.0f);
}

void hf_text(SDL_Renderer *ren, const hf_font *f, float x, float y, const char *s, SDL_FColor color) {
  if (!ren || !f || !s) return;
  draw_run(ren, f, x, y, s, color);
}

void hf_text_fmt(SDL_Renderer *ren, const hf_font *f, float x, float y, SDL_FColor color, const char *fmt, ...) {
  char buf[512];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  hf_text(ren, f, x, y, buf, color);
}

void hf_text_right(SDL_Renderer *ren, const hf_font *f, float x, float y, const char *s, SDL_FColor color) {
  if (!ren || !f || !s) return;
  hf_text(ren, f, x - (float)hf_text_width(f, s), y, s, color);
}

void hf_text_center(SDL_Renderer *ren, const hf_font *f, float x, float y, const char *s, SDL_FColor color) {
  if (!ren || !f || !s) return;
  hf_text(ren, f, x - (float)hf_text_width(f, s) * 0.5f, y, s, color);
}

void hf_text_plate(SDL_Renderer *ren, const hf_font *f, float x, float y, const char *s, SDL_FColor color) {
  if (!ren || !f || !s) return;
  // A one-pixel dark offset is enough to hold the glyphs apart from a busy
  // background without drawing a full box.
  const SDL_FColor shade = {0.0f, 0.0f, 0.0f, color.a * 0.85f};
  hf_text(ren, f, x + f->scale, y + f->scale, s, shade);
  hf_text(ren, f, x, y, s, color);
}
