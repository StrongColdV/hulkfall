// hull-dump.c — write every hull the generator can roll into a PNG, headlessly.
//
// The other way to look at hull art is `--shot`, which opens a window and takes
// the keyboard from whoever is playing — a real cost when the person playing is
// also the person asking for the art to change. This tool bakes the same hulls
// through the same code into a software render target and writes them out at
// their own resolution, so the painter can be iterated on while a battle is
// running in another window.
//
//   cc -std=c11 -O2 -Isrc tools/hull-dump.c src/engine/*.o src/game/*.o
//      $(pkg-config --libs sdl3 zlib) -lm -o .tmp/hull-dump
//   .tmp/hull-dump .tmp/art/after            # every faction and size, seeded
//   .tmp/hull-dump .tmp/art/after --named    # the authored hulls instead
//   .tmp/hull-dump .tmp/art/after --art      # the drawn PNG hulls, if present
//
// A sheet is written when more than one hull is dumped: every sprite is blitted
// side by side onto one canvas, which is what makes a family of hulls
// comparable at a glance instead of one file at a time.
#include <stdio.h>
#include <string.h>

#include "engine/png.h"
#include "game/hull_art.h"
#include "game/ship.h"

// A software renderer, because a sprite is a render target and the tool must
// not need a display: every SDL call below is one that works off-screen.
static SDL_Renderer *soft_renderer(SDL_Surface **canvas) {
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    fprintf(stderr, "hull-dump: no video: %s\n", SDL_GetError());
    return NULL;
  }
  *canvas = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_ARGB8888);
  if (!*canvas) {
    fprintf(stderr, "hull-dump: no canvas: %s\n", SDL_GetError());
    return NULL;
  }
  SDL_Renderer *ren = SDL_CreateSoftwareRenderer(*canvas);
  if (!ren) fprintf(stderr, "hull-dump: no renderer: %s\n", SDL_GetError());
  return ren;
}

// The sprite's own pixels. A generated hull lives only in its texture, so the
// texture is read back; a drawn hull keeps the surface it was loaded from.
static SDL_Surface *sprite_pixels(SDL_Renderer *ren, const hf_sprite *s) {
  if (s->src) {
    SDL_Surface *out = SDL_ConvertSurface(s->src, SDL_PIXELFORMAT_RGBA32);
    return out;
  }
  if (!SDL_SetRenderTarget(ren, s->tex)) return NULL;
  SDL_Surface *shot = SDL_RenderReadPixels(ren, NULL);
  SDL_SetRenderTarget(ren, NULL);
  if (!shot) return NULL;
  SDL_Surface *out = SDL_ConvertSurface(shot, SDL_PIXELFORMAT_RGBA32);
  SDL_DestroySurface(shot);
  return out;
}

typedef struct {
  char name[64];
  SDL_Surface *surf;
} dumped;

// One row of hulls, laid on a dark field. The margin and the gaps are in the
// sheet so that hulls do not touch: two silhouettes meeting look like one hull.
static void write_sheet(const char *path, dumped *items, int n) {
  int cols = 1;
  while (cols * cols < n) cols++;
  const int rows = (n + cols - 1) / cols;

  int cw[16] = {0}, ch[16] = {0};
  for (int i = 0; i < n; i++) {
    const int c = i % cols, r = i / cols;
    if (items[i].surf->w > cw[c]) cw[c] = items[i].surf->w;
    if (items[i].surf->h > ch[r]) ch[r] = items[i].surf->h;
  }
  const int gap = 16;
  int w = gap, h = gap;
  for (int c = 0; c < cols; c++) w += cw[c] + gap;
  for (int r = 0; r < rows; r++) h += ch[r] + gap;
  if (w > 8000 || h > 8000) { // a capital sheet is 6 x 500 px; this is a guard
    fprintf(stderr, "hull-dump: sheet %dx%d too large, skipping\n", w, h);
    return;
  }

  SDL_Surface *sheet = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
  if (!sheet) return;
  SDL_FillSurfaceRect(sheet, NULL, SDL_MapRGBA(SDL_GetPixelFormatDetails(sheet->format), NULL, 12, 14, 20, 255));

  int x = gap, y = gap;
  for (int r = 0; r < rows; r++) {
    x = gap;
    for (int c = 0; c < cols; c++) {
      const int i = r * cols + c;
      if (i < n) {
        SDL_Rect dst = {x + (cw[c] - items[i].surf->w) / 2, y + ch[r] - items[i].surf->h, 0, 0};
        SDL_BlitSurface(items[i].surf, NULL, sheet, &dst);
      }
      x += cw[c] + gap;
    }
    y += ch[r] + gap;
  }
  if (!hf_png_save_rgba(path, sheet)) fprintf(stderr, "hull-dump: cannot write %s\n", path);
  else printf("  %-28s %4dx%-4d  %d hull(s)\n", path, w, h, n);
  SDL_DestroySurface(sheet);
}

int main(int argc, char **argv) {
  const char *prefix = argc > 1 ? argv[1] : ".tmp/hull";
  bool named = false, drawn = false;
  for (int i = 2; i < argc; i++) {
    if (!strcmp(argv[i], "--named")) named = true;
    else if (!strcmp(argv[i], "--art")) drawn = true;
  }

  SDL_Surface *canvas = NULL;
  SDL_Renderer *ren = soft_renderer(&canvas);
  if (!ren) return 1;

  dumped items[HF_NAMED_HULLS_N > 64 ? HF_NAMED_HULLS_N : 64];
  int n = 0;
  hf_rng rng;
  hf_rng_seed(&rng, 20260923, 0x111);

  if (drawn) {
    hf_hull_art_set set;
    const int got = hf_hull_art_load(&set, "assets/ships/pirate");
    for (int i = 0; i < got && n < 64; i++) {
      hf_ship_design d;
      if (!hf_hull_art_design(&set.items[i], ren, &d, 4242, HF_FACTION_PIRATE)) continue;
      SDL_Surface *px = sprite_pixels(ren, d.sprite);
      if (px) {
        snprintf(items[n].name, sizeof items[n].name, "%s", set.items[i].name);
        items[n].surf = px;
        printf("  %-28s %4dx%-4d %2dx%-2d grid\n", items[n].name, px->w, px->h, d.gw, d.gh);
        n++;
      }
      hf_ship_design_free(&d);
    }
    hf_hull_art_free(&set);
  } else if (named) {
    for (int i = 0; i < HF_NAMED_HULLS_N && n < 64; i++) {
      hf_ship_design d;
      if (!hf_named_hull_generate(&d, ren, i)) continue;
      SDL_Surface *px = sprite_pixels(ren, d.sprite);
      if (px) {
        snprintf(items[n].name, sizeof items[n].name, "%s", d.name ? d.name : "?");
        items[n].surf = px;
        printf("  %-28s %4dx%-4d %2dx%-2d grid\n", items[n].name, px->w, px->h, d.gw, d.gh);
        n++;
      }
      hf_ship_design_free(&d);
    }
  } else {
    // One hull per faction and size, which is the whole roster's range: the
    // generator picks a size class and a faction and everything else is seed.
    for (int f = 0; f < HF_FACTION_COUNT; f++) {
      for (int s = 0; s < HF_SIZE_COUNT && n < 64; s++) {
        hf_ship_design d;
        if (!hf_ship_generate(&d, ren, &rng, (hf_faction)f, (hf_size_class)s)) continue;
        SDL_Surface *px = sprite_pixels(ren, d.sprite);
        if (px) {
          snprintf(items[n].name, sizeof items[n].name, "%s-%s", hf_faction_name((hf_faction)f),
                   hf_size_name((hf_size_class)s));
          items[n].surf = px;
          printf("  %-28s %4dx%-4d %2dx%-2d grid\n", items[n].name, px->w, px->h, d.gw, d.gh);
          n++;
        }
        hf_ship_design_free(&d);
      }
    }
  }

  char path[512];
  snprintf(path, sizeof path, "%s-sheet.png", prefix);
  write_sheet(path, items, n);
  for (int i = 0; i < n; i++) {
    snprintf(path, sizeof path, "%s-%02d-%s.png", prefix, i, items[i].name);
    hf_png_save_rgba(path, items[i].surf);
    SDL_DestroySurface(items[i].surf);
  }
  printf("hull-dump: %d hull(s)\n", n);

  SDL_DestroyRenderer(ren);
  SDL_DestroySurface(canvas);
  SDL_Quit();
  return n > 0 ? 0 : 1;
}
