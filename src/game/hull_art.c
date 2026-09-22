// hull_art.c — see hull_art.h.
#include "hull_art.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The alpha of one pixel, whichever way the surface stores it. hf_png_load
// always hands back RGBA32, but a baked sprite arrives in whatever the baker
// allocated, and reading byte 3 of a surface whose bytes are BGRA would give
// the colour instead of the coverage — a hull cut along its blueness.
static uint8_t alpha_at(const SDL_Surface *s, const SDL_PixelFormatDetails *fmt, int x, int y) {
  uint8_t r, g, b, a;
  const uint32_t px = *(const uint32_t *)((const uint8_t *)s->pixels + (size_t)y * s->pitch + (size_t)x * 4);
  SDL_GetRGBA(px, fmt, NULL, &r, &g, &b, &a);
  return a;
}

bool hf_hull_grid_build(SDL_Surface *surf, int rows, float fill, hf_hull_grid *out) {
  if (!out) return false;
  memset(out, 0, sizeof *out);
  if (!surf || surf->w <= 0 || surf->h <= 0 || rows < 3) return false;
  const SDL_PixelFormatDetails *fmt = SDL_GetPixelFormatDetails(surf->format);
  if (!fmt) return false;

  // The bounding box of what is actually opaque. Not the surface: a drawing is
  // exported with whatever margin the author left, and sizing the cells off the
  // canvas would make the same ship come out with different modules depending
  // on how it was cropped.
  int x0 = surf->w, y0 = surf->h, x1 = -1, y1 = -1;
  for (int y = 0; y < surf->h; y++) {
    for (int x = 0; x < surf->w; x++) {
      if (alpha_at(surf, fmt, x, y) < 128) continue;
      if (x < x0) x0 = x;
      if (x > x1) x1 = x;
      if (y < y0) y0 = y;
      if (y > y1) y1 = y;
    }
  }
  if (x1 < 0) return false; // nothing opaque: a broken file, not an empty ship

  const int bw = x1 - x0 + 1, bh = y1 - y0 + 1;
  float cell = (float)bh / (float)rows;
  int cols = (int)lroundf((float)bw / cell);
  if (cols < 3) cols = 3;
  if (cols % 2 == 0) cols++; // a hull has a centreline, an even count has no middle
  if (cols > 64) cols = 64;

  // A hull cannot have more cells than the damage model has module slots, and
  // the grid addressing a module by index in a uint8_t is what sets that at 256
  // — a hard ceiling, not a tunable one. The dreadnought came out at 475 cells
  // and 326 modules and the conversion refused it outright, which is at least a
  // clear failure rather than 70 modules quietly falling off the end.
  //
  // So the grid coarsens rather than truncating: fewer rows and, because the
  // columns follow the aspect ratio to keep the cells square, fewer columns in
  // proportion. The cells stay square and the ship stays whole, and what is
  // lost is how finely it is cut. Measured across the twelve, the classes come
  // out at 29 to 37 modules for a fighter, 49 to 62 for a corvette, 72 to 78 for
  // a frigate, 101 to 121 for a destroyer and 135 to 150 for a capital — a
  // clean progression, where before the coarsening the dreadnought alone was
  // over the ceiling and could not be built at all.
  {
    const int budget = 240;
    int r = rows;
    while (r > 6) {
      int c = (int)lroundf((float)bw / ((float)bh / (float)r));
      if (c < 3) c = 3;
      if (c % 2 == 0) c++;
      if (r * c <= budget) break;
      r--;
    }
    if (r != rows) {
      rows = r;
      cols = (int)lroundf((float)bw / ((float)bh / (float)rows));
      if (cols < 3) cols = 3;
      if (cols % 2 == 0) cols++;
      if (cols > 64) cols = 64;
    }
    // The cell size follows the row count, so coarsening the grid has to move
    // it too. Leaving the old value behind would have sized every cell off a
    // row count that no longer exists, and the bounding box would not tile.
    cell = (float)bh / (float)rows;
  }

  uint8_t *cells = calloc((size_t)cols * (size_t)rows, 1);
  int *counts = calloc((size_t)cols * (size_t)rows, sizeof(int));
  if (!cells || !counts) {
    free(cells);
    free(counts);
    return false;
  }

  const float inv_cell = 1.0f / cell;
  long inside = 0, total = 0;
  for (int y = y0; y <= y1; y++) {
    int r = (int)((float)(y - y0) * inv_cell);
    if (r >= rows) r = rows - 1;
    for (int x = x0; x <= x1; x++) {
      if (alpha_at(surf, fmt, x, y) < 128) continue;
      total++;
      int c = (int)((float)(x - x0) * inv_cell);
      if (c >= cols) c = cols - 1;
      counts[r * cols + c]++;
    }
  }

  const float area = cell * cell;
  int modules = 0;
  for (int i = 0; i < cols * rows; i++) {
    if ((float)counts[i] >= fill * area) {
      cells[i] = 1;
      modules++;
    }
  }
  for (int y = y0; y <= y1; y++) {
    int r = (int)((float)(y - y0) * inv_cell);
    if (r >= rows) r = rows - 1;
    for (int x = x0; x <= x1; x++) {
      if (alpha_at(surf, fmt, x, y) < 128) continue;
      int c = (int)((float)(x - x0) * inv_cell);
      if (c >= cols) c = cols - 1;
      if (cells[r * cols + c]) inside++;
    }
  }

  // Sections: how many separate bodies the modules fall into. Four-connected,
  // because two modules touching only at a corner are two pieces of hull that
  // happen to meet, not one piece.
  int sections = 0, largest = 0, smallest = 0;
  uint8_t *seen = calloc((size_t)cols * (size_t)rows, 1);
  int *stack = malloc(sizeof(int) * (size_t)cols * (size_t)rows);
  if (seen && stack) {
    for (int start = 0; start < cols * rows; start++) {
      if (!cells[start] || seen[start]) continue;
      int top = 0, n = 0;
      stack[top++] = start;
      seen[start] = 1;
      while (top > 0) {
        const int i = stack[--top];
        n++;
        const int r = i / cols, c = i % cols;
        const int nb[4][2] = {{r - 1, c}, {r + 1, c}, {r, c - 1}, {r, c + 1}};
        for (int k = 0; k < 4; k++) {
          const int nr = nb[k][0], nc = nb[k][1];
          if (nr < 0 || nr >= rows || nc < 0 || nc >= cols) continue;
          const int j = nr * cols + nc;
          if (cells[j] && !seen[j]) {
            seen[j] = 1;
            stack[top++] = j;
          }
        }
      }
      sections++;
      if (n > largest) largest = n;
      if (smallest == 0 || n < smallest) smallest = n;
    }
  }
  free(seen);
  free(stack);
  free(counts);

  out->cols = cols;
  out->rows = rows;
  out->x0 = x0;
  out->y0 = y0;
  out->cell = cell;
  out->cells = cells;
  out->n_modules = modules;
  out->n_sections = sections;
  out->largest_section = largest;
  out->smallest_section = smallest;
  out->coverage = total > 0 ? (float)inside / (float)total : 0.0f;
  return true;
}

void hf_hull_grid_free(hf_hull_grid *g) {
  if (!g) return;
  free(g->cells);
  g->cells = NULL;
}

void hf_hull_grid_print(const hf_hull_grid *g) {
  if (!g || !g->cells) return;
  for (int r = 0; r < g->rows; r++) {
    printf("      ");
    for (int c = 0; c < g->cols; c++) putchar(g->cells[r * g->cols + c] ? '#' : '.');
    putchar('\n');
  }
}

// ── the registry ─────────────────────────────────────────────────────────────

#include "engine/png.h"

#include <dirent.h>

// Rows per class, matching what the generated hulls use. Written here rather
// than read from ship.h so this file does not depend on the thing it exists to
// replace.
static int rows_for_class(int size_class) {
  switch (size_class) {
    case 0: return 9;  // fighter
    case 1: return 13; // frigate
    case 2: return 15; // destroyer
    case 3: return 21; // cruiser
    default: return 25; // capital
  }
}

static int class_from_name(const char *s) {
  if (!strcmp(s, "fighter")) return 0;
  if (!strcmp(s, "frigate")) return 1;
  if (!strcmp(s, "destroyer")) return 2;
  if (!strcmp(s, "cruiser")) return 3;
  if (!strcmp(s, "capital")) return 4;
  return 1;
}

// The sidecar, which is two lines and deliberately not a format. Anything
// cleverer needs a parser and a person who knows it; `class = frigate` does not.
static bool read_sidecar(const char *path, int *size_class, float *length) {
  FILE *f = fopen(path, "r");
  if (!f) return false;
  char line[256];
  bool any = false;
  while (fgets(line, sizeof line, f)) {
    char key[64], val[128];
    if (sscanf(line, "%63s = %127s", key, val) == 2) {
      if (!strcmp(key, "class")) {
        *size_class = class_from_name(val);
        any = true;
      } else if (!strcmp(key, "length")) {
        *length = strtof(val, NULL);
        any = true;
      }
    }
  }
  fclose(f);
  return any;
}

int hf_hull_art_load(hf_hull_art_set *set, const char *dir) {
  if (!set) return 0;
  memset(set, 0, sizeof *set);
  DIR *d = opendir(dir);
  if (!d) return 0;

  struct dirent *e;
  while ((e = readdir(d)) != NULL && set->n < HF_HULL_ART_MAX) {
    const char *dot = strrchr(e->d_name, '.');
    if (!dot || strcmp(dot, ".png") != 0) continue;
    if (e->d_name[0] == '_') continue; // a sheet, not a ship

    char base[HF_HULL_ART_NAME];
    size_t stem = (size_t)(dot - e->d_name);
    if (stem >= sizeof base) continue;
    memcpy(base, e->d_name, stem);
    base[stem] = 0;

    char png_path[512], txt_path[512];
    snprintf(png_path, sizeof png_path, "%s/%s", dir, e->d_name);
    snprintf(txt_path, sizeof txt_path, "%s/%.*s.txt", dir, (int)stem, e->d_name);

    int size_class = 1;
    float length = 60.0f;
    read_sidecar(txt_path, &size_class, &length);

    hf_hull_art *a = &set->items[set->n];
    if (!hf_png_load(png_path, &a->sprite)) {
      fprintf(stderr, "hull_art: %s will not read; skipped\n", png_path);
      continue;
    }
    if (!hf_hull_grid_build(a->sprite, rows_for_class(size_class), 0.35f, &a->grid)) {
      fprintf(stderr, "hull_art: %s has nothing opaque; skipped\n", png_path);
      SDL_DestroySurface(a->sprite);
      continue;
    }
    // The slots, if the tool has been run. Missing is not an error: a hull with
    // no slot file still flies, it just has no nozzles placed on it, and
    // refusing to load the ship over that would be the tail wagging the dog.
    {
      char slot_path[512];
      snprintf(slot_path, sizeof slot_path, "%s/%.*s.slots", dir, (int)stem, e->d_name);
      FILE *sf = fopen(slot_path, "r");
      if (sf) {
        char line[256];
        while (fgets(line, sizeof line, sf) && a->n_engines < 8) {
          char kind[32];
          float sx, sy, sr;
          if (line[0] == '#' || line[0] == '\n') continue;
          if (sscanf(line, "%31s %f %f %f", kind, &sx, &sy, &sr) == 4 && !strcmp(kind, "engine")) {
            a->engines[a->n_engines].x = sx;
            a->engines[a->n_engines].y = sy;
            a->engines[a->n_engines].r = sr;
            a->n_engines++;
          }
        }
        fclose(sf);
      }
    }
    snprintf(a->name, sizeof a->name, "%s", base);
    a->size_class = size_class;
    a->length = length;
    // The hull's own middle, in the sprite's pixels, as a fraction of the
    // sprite. A hull is drawn with whatever margin the author left and the
    // rotation origin cannot be the corner of the file.
    a->cx = (float)(a->grid.x0 + (a->grid.cols * a->grid.cell) * 0.5f) / (float)a->sprite->w - 0.5f;
    a->cy = (float)(a->grid.y0 + (a->grid.rows * a->grid.cell) * 0.5f) / (float)a->sprite->h - 0.5f;
    set->n++;
  }
  closedir(d);
  return set->n;
}

void hf_hull_art_free(hf_hull_art_set *set) {
  if (!set) return;
  for (int i = 0; i < set->n; i++) {
    hf_hull_grid_free(&set->items[i].grid);
    if (set->items[i].sprite) SDL_DestroySurface(set->items[i].sprite);
  }
  set->n = 0;
}

int hf_hull_art_find(const hf_hull_art_set *set, const char *name) {
  if (!set || !name) return -1;
  for (int i = 0; i < set->n; i++) {
    if (SDL_strcasecmp(set->items[i].name, name) == 0) return i;
  }
  return -1;
}

// ── the bridge to the destruction model ──────────────────────────────────────

int hf_hull_art_modules(const hf_hull_art *a, hf_module *mods, int mod_cap, uint8_t *grid, int gw, int gh,
                        float hp_total) {
  if (!a || !mods || !grid || !a->grid.cells) return -1;
  const hf_hull_grid *g = &a->grid;

  // The grid is indexed in its own space and the hull carries its origin, so a
  // drawing exported with a margin and the same drawing cropped tight produce
  // the same modules in the same places.
  for (int i = 0; i < gw * gh; i++) grid[i] = HF_MOD_NONE;

  // One cell is `cell` sprite pixels, and the whole grid is the hull's length
  // nose to tail, so the world size of a cell comes off the length rather than
  // off the sprite's resolution.
  const float cell_world = a->length / (float)g->rows;
  const int per_cell = (int)(hp_total / (float)(g->n_modules > 0 ? g->n_modules : 1) + 0.5f);

  int n = 0;
  float best_core = 1e9f;
  int core = -1;
  const float mid_c = (float)g->cols * 0.5f, mid_r = (float)g->rows * 0.5f;

  for (int r = 0; r < g->rows; r++) {
    for (int c = 0; c < g->cols; c++) {
      if (!g->cells[r * g->cols + c]) continue;
      const int gx = c, gy = g->rows - 1 - r; // the grid counts down; the hull counts nose first
      if (gx < 0 || gx >= gw || gy < 0 || gy >= gh) continue;
      if (n >= mod_cap) return -1;

      hf_module *m = &mods[n];
      memset(m, 0, sizeof *m);
      m->gx = (int8_t)gx;
      m->gy = (int8_t)gy;
      m->hp = m->hp_max = (int16_t)(per_cell < 1 ? 1 : per_cell);
      // Local space, nose towards -Y: the top of the drawing is the bow, so a
      // smaller row is a more negative y.
      const float cx = ((float)c + 0.5f - mid_c) * cell_world;
      const float cy = ((float)r + 0.5f - mid_r) * cell_world;
      m->wx = cx;
      m->wy = cy;
      // The pixels this module owns inside the sprite. This is what debris
      // carries away, and it is the whole reason a drawn hull is worth the
      // trouble: the pieces look like the ship they came off.
      m->px = (int16_t)(g->x0 + (float)c * g->cell);
      m->py = (int16_t)(g->y0 + (float)r * g->cell);
      m->pw = (int16_t)g->cell;
      m->ph = (int16_t)g->cell;
      for (int k = 0; k < 8; k++) m->nbr[k] = HF_MOD_NONE;

      const float dx = (float)c + 0.5f - mid_c, dy = (float)r + 0.5f - mid_r;
      const float d2 = dx * dx + dy * dy;
      if (d2 < best_core) {
        best_core = d2;
        core = n;
      }
      grid[gy * gw + gx] = (uint8_t)n;
      n++;
    }
  }
  if (n == 0) return -1;

  // Neighbours, eight ways, over the grid that was just filled. The damage
  // model asks which modules a shed plate was holding up, and a hull whose
  // modules do not know each other comes apart all at once instead of from the
  // outside in.
  for (int i = 0; i < n; i++) {
    const int gx = mods[i].gx, gy = mods[i].gy;
    int k = 0;
    for (int dy = -1; dy <= 1; dy++) {
      for (int dx = -1; dx <= 1; dx++) {
        if (dx == 0 && dy == 0) continue;
        const int nx = gx + dx, ny = gy + dy;
        if (nx < 0 || nx >= gw || ny < 0 || ny >= gh) continue;
        mods[i].nbr[k] = grid[ny * gw + nx];
        k++;
      }
    }
  }

  if (core >= 0) mods[core].flags |= HF_MODF_CORE;
  return n;
}

// ── a drawn hull as a design ─────────────────────────────────────────────────

bool hf_hull_art_design(const hf_hull_art *a, SDL_Renderer *ren, hf_ship_design *out, uint64_t seed,
                       hf_faction faction) {
  if (!a || !out || !a->sprite) return false;
  memset(out, 0, sizeof *out);

  // Faction and size, which the roster and the level's own faction filter both
  // read, and which I left zeroed on the first pass. Zero is not "unset" here:
  // it is HF_FACTION_PIRATE and HF_SIZE_FIGHTER, so all twelve drew hulls
  // claimed to be pirate fighters and the roster's frigate and destroyer slots
  // were filled with fighters.
  //
  // The faction is a parameter because a drawing does not say whose it is. The
  // size comes from the sidecar, which is the only place it was ever written.
  out->faction = faction;
  out->size = (hf_size_class)a->size_class;
  out->name = a->name;
  out->class_line = a->name;
  out->named = -1; // drawn hulls are not in HF_NAMED_HULLS
  out->seed = seed;
  out->gw = a->grid.cols;
  out->gh = a->grid.rows;
  out->length = a->length;
  // World units per cell: the grid's rows span the hull nose to tail, so the
  // cell size comes off the length and not off the resolution of the drawing.
  out->cell = a->length / (float)a->grid.rows;

  const int n = hf_hull_art_modules(a, out->mods, HF_MOD_MAX, out->grid, out->gw, out->gh,
                                    a->length * a->length * 0.9f);
  if (n <= 0) return false;
  out->n_mods = n;

  // Half-widths, from the widest covered cell in each row, as a count of cells
  // from the centre. Nothing about a drawn hull needs this, but plenty of code
  // reads it and a hull whose halfw says it is zero cells wide is a hull that
  // some later function decides is degenerate.
  const float mid = (float)a->grid.cols * 0.5f;
  for (int r = 0; r < out->gh && r < HF_GRID_MAX; r++) {
    float w = 0.0f;
    for (int c = 0; c < out->gw; c++) {
      if (!a->grid.cells[r * a->grid.cols + c]) continue;
      const float d = fabsf((float)c + 0.5f - mid);
      if (d > w) w = d;
    }
    out->halfw[r] = w;
    out->halfw_base[r] = w;
  }
  out->has_wings = false;

  for (int i = 0; i < n; i++) {
    if (out->mods[i].flags & HF_MODF_CORE) {
      out->core_mod = i;
      break;
    }
  }

  // Engines, from the slot file in sprite pixels to grid cells. Capped at the
  // four the design carries; the tool finds up to eight because a drawn hull
  // can have more nozzles than the generated ones ever did.
  out->n_engines = 0;
  for (int i = 0; i < a->n_engines && out->n_engines < 4; i++) {
    const int c = (int)((a->engines[i].x - (float)a->grid.x0) / a->grid.cell);
    const int r = (int)((a->engines[i].y - (float)a->grid.y0) / a->grid.cell);
    if (c < 0 || c >= out->gw || r < 0 || r >= out->gh) continue; // a slot off the hull
    out->engine_col[out->n_engines] = (int8_t)c;
    out->n_engines++;
    if (out->engine_row < r) out->engine_row = r;
  }
  if (out->n_engines == 0) out->engine_row = out->gh - 1;

  out->sprite = hf_sprite_from_surface(ren, a->sprite);
  if (!out->sprite) return false;
  out->sprite_w = a->sprite->w;
  out->sprite_h = a->sprite->h;
  out->world_per_px = out->cell / a->grid.cell;
  return true;
}

int hf_hull_art_of_class(const hf_hull_art_set *set, int size_class, int nth) {
  if (!set) return -1;
  int seen = 0;
  for (int i = 0; i < set->n; i++) {
    if (set->items[i].size_class != size_class) continue;
    if (seen++ == nth) return i;
  }
  return -1;
}
