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

  // Sorted by name before anything is loaded, because the order of `readdir` is
  // whatever the filesystem feels like returning. It happens to be stable for
  // an unchanged directory, so this looked fine — but the roster index of every
  // drawn hull is its position in this list, and the roster index is what the
  // whole run is generated from. Adding one file to the directory renumbered
  // twelve ships, and the same seed produced a different battle. A contract that
  // says "the same seed gives the same PNG" cannot rest on directory order.
  //
  // The comparison is `strcmp` on the file name rather than anything cleverer:
  // these are the artist's own names, and the order they sort into is the order
  // the files are listed in, which is the order a person would predict.
  // A full file name, not the 40-character display name: these are the
  // artist's files and a name that does not fit would be silently truncated
  // into a different ship.
  char names[HF_HULL_ART_MAX][260];
  int n_names = 0;
  struct dirent *e;
  while ((e = readdir(d)) != NULL && n_names < HF_HULL_ART_MAX) {
    const char *name = e->d_name;
    const char *dot = strrchr(name, '.');
    if (!dot || strcmp(dot, ".png") != 0) continue;
    if (name[0] == '_') continue; // a sheet, not a ship
    snprintf(names[n_names], sizeof names[0], "%s", name);
    n_names++;
  }
  for (int a = 1; a < n_names; a++) {
    char key[sizeof names[0]];
    snprintf(key, sizeof key, "%s", names[a]);
    int b = a - 1;
    while (b >= 0 && strcmp(names[b], key) > 0) {
      snprintf(names[b + 1], sizeof names[0], "%s", names[b]);
      b--;
    }
    snprintf(names[b + 1], sizeof names[0], "%s", key);
  }

  for (int ni = 0; ni < n_names && set->n < HF_HULL_ART_MAX; ni++) {
    const char *fname = names[ni];

    char base[HF_HULL_ART_NAME];
    size_t stem = (size_t)(strrchr(fname, '.') - fname);
    if (stem >= sizeof base) continue;
    memcpy(base, fname, stem);
    base[stem] = 0;

    // Built with lengths checked rather than with snprintf, because a path that
    // does not fit truncates into a *different* file — which then loads as a
    // ship with no sidecar and no slots, and gets blamed on the artwork. The
    // compiler cannot bound `dir`, so it warns about every snprintf here; the
    // explicit check is both the answer to the warning and the thing the warning
    // is actually about.
    char png_path[1024], txt_path[1024];
    const size_t dlen = strlen(dir), flen = strlen(fname);
    if (dlen + flen + 8 >= sizeof png_path || stem + 8 >= sizeof txt_path) continue;
    memcpy(png_path, dir, dlen);
    png_path[dlen] = '/';
    memcpy(png_path + dlen + 1, fname, flen + 1);
    memcpy(txt_path, png_path, dlen + 1 + stem);
    memcpy(txt_path + dlen + 1 + stem, ".txt", 5);

    int size_class = 1;
    float length = 60.0f;
    read_sidecar(txt_path, &size_class, &length);

    hf_hull_art *a = &set->items[set->n];
    if (!hf_png_load(png_path, &a->sprite)) {
      fprintf(stderr, "hull_art: %s will not read; skipped\n", png_path);
      continue;
    }
    if (!hf_hull_grid_build(a->sprite, hf_ship_rows_for_size((hf_size_class)size_class), 0.35f, &a->grid)) {
      fprintf(stderr, "hull_art: %s has nothing opaque; skipped\n", png_path);
      SDL_DestroySurface(a->sprite);
      continue;
    }
    // The slots, if the tool has been run. Missing is not an error: a hull with
    // no slot file still flies, it just has no nozzles placed on it, and
    // refusing to load the ship over that would be the tail wagging the dog.
    {
      char slot_path[512];
      snprintf(slot_path, sizeof slot_path, "%s/%.*s.slots", dir, (int)stem, fname);
      FILE *sf = fopen(slot_path, "r");
      if (sf) {
        char line[256];
        while (fgets(line, sizeof line, sf)) {
          char kind[32];
          float sx, sy, sr;
          if (line[0] == '#' || line[0] == '\n') continue;
          if (sscanf(line, "%31s %f %f %f", kind, &sx, &sy, &sr) != 4) continue;
          if (!strcmp(kind, "engine") && a->n_engines < 8) {
            a->engines[a->n_engines].x = sx;
            a->engines[a->n_engines].y = sy;
            a->engines[a->n_engines].r = sr;
            a->n_engines++;
          } else if (!strcmp(kind, "gun") && a->n_guns < 16) {
            a->guns[a->n_guns].x = sx;
            a->guns[a->n_guns].y = sy;
            a->guns[a->n_guns].r = sr;
            a->n_guns++;
          } else if (!strcmp(kind, "rcs") && a->n_rcs < 8) {
            a->rcs[a->n_rcs].x = sx;
            a->rcs[a->n_rcs].y = sy;
            a->rcs[a->n_rcs].r = sr;
            a->n_rcs++;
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

// ── what the cells are ───────────────────────────────────────────────────────
//
// The generated hulls get their anatomy from the silhouette curve: the belt
// amidships, the centre-line run, a casemate around each mount, a handling room
// inboard of it. A drawn hull has no curve, but it has something better — the
// artist's own intentions, already in the picture. The engines glow and were
// found from that. The guns stand on the shoulders and were placed from the
// structure. The spine is where the drawing runs unbroken from bow to stern.
//
// Before this existed, every module of a drawn hull had kind HF_CELL_EMPTY.
// That is not a cosmetic gap. The damage model reads kinds: armour takes the hit
// first, a spar failing lights the break fuse, a weapon module is what a
// hardpoint is. A hull of featureless cells has no plating to speak of, no spine
// to break and no guns to shoot off — and, measured, its structure can never
// fail at all, because the fuse needs two spars and there were none. A pirate
// ship could not come apart. It died by reactor and by nothing else.
static int module_at_cell(const hf_ship_design *d, int gx, int gy) {
  if (gx < 0 || gy < 0 || gx >= d->gw || gy >= d->gh) return -1;
  const uint8_t m = d->grid[gy * d->gw + gx];
  return m == HF_MOD_NONE ? -1 : (int)m;
}

// The module a hardpoint lands on.
//
// Matched in sprite pixels, against each module's own pixel rectangle, and not
// by converting the slot to a cell. The first version did the conversion and
// found nothing: it assumed the grid the slot file was written against is the
// grid the game builds, and it is not — the tool used one row count per class
// and hull_art.c uses another, and a capital's grid is coarsened again when it
// comes out over the module budget. A slot is a point in the drawing and a
// module is a patch of the drawing, so the question "which patch is this point
// on" needs nothing but the drawing.
static int module_at_slot(const hf_ship_design *d, const hf_hull_art *a, float px, float py) {
  int best = -1;
  float best_d2 = 1e18f;
  for (int i = 0; i < d->n_mods; i++) {
    const hf_module *m = &d->mods[i];
    const float cx = (float)m->px + (float)m->pw * 0.5f;
    const float cy = (float)m->py + (float)m->ph * 0.5f;
    const float dx = px - cx, dy = py - cy;
    const float d2 = dx * dx + dy * dy;
    if (d2 < best_d2) {
      best_d2 = d2;
      best = i;
    }
  }
  // A slot more than a couple of cells from any module is off the hull — a
  // mount the tool placed on a boom the grid called empty — and is dropped
  // rather than snapped onto whatever happens to be nearest.
  const float limit = 2.5f * (a->grid.cell > 0.0f ? a->grid.cell : 8.0f);
  return best_d2 <= limit * limit ? best : -1;
}

static void assign_anatomy(hf_ship_design *out, const hf_hull_art *a) {
  const int gw = out->gw, gh = out->gh;

  // Plating first, and only plating: a cell with nothing outside it is an edge,
  // which is where a hull's armour is.
  for (int i = 0; i < out->n_mods; i++) {
    hf_module *m = &out->mods[i];
    const bool edge = module_at_cell(out, m->gx - 1, m->gy) < 0 || module_at_cell(out, m->gx + 1, m->gy) < 0 ||
                      module_at_cell(out, m->gx, m->gy - 1) < 0 || module_at_cell(out, m->gx, m->gy + 1) < 0;
    m->kind = edge ? HF_CELL_ARMOR : HF_CELL_STRUCTURE;
  }

  // The core, at the middle of the drawing, is a reactor. One is enough: a hull
  // drawn by hand has one power plant and the grid flags one cell.
  if (out->core_mod >= 0) out->mods[out->core_mod].kind = HF_CELL_REACTOR;

  // Engines, from the slot file. A nozzle is a module that can be shot off, and
  // shooting it off is what stops the ship: it is the one part whose loss is
  // visible from outside and legible from the inside.
  for (int i = 0; i < a->n_engines; i++) {
    const int m = module_at_slot(out, a, a->engines[i].x, a->engines[i].y);
    if (m >= 0) out->mods[m].kind = HF_CELL_ENGINE;
  }

  if (getenv("HF_DBG_ANATOMY")) {
    fprintf(stderr, "anatomy %s: %d mods, %d engines, %d guns, cell %.1f, grid %dx%d\n", a->name, out->n_mods,
            a->n_engines, a->n_guns, (double)a->grid.cell, out->gw, out->gh);
    for (int i = 0; i < a->n_engines; i++) {
      fprintf(stderr, "  engine slot %.0f,%.0f -> module %d\n", (double)a->engines[i].x, (double)a->engines[i].y,
              module_at_slot(out, a, a->engines[i].x, a->engines[i].y));
    }
    for (int i = 0; i < a->n_guns; i++) {
      fprintf(stderr, "  gun slot %.0f,%.0f -> module %d\n", (double)a->guns[i].x, (double)a->guns[i].y,
              module_at_slot(out, a, a->guns[i].x, a->guns[i].y));
    }
  }

  // Guns, and a casemate around each: the heavy belt a turret is built into.
  // That is where the generator puts ARMOR_HEAVY too, and for the same reason —
  // a mount is the part of a hull that is expected to be shot at.
  int gun_mods[16];
  int n_gun_mods = 0;
  for (int i = 0; i < a->n_guns && n_gun_mods < 16; i++) {
    const int m = module_at_slot(out, a, a->guns[i].x, a->guns[i].y);
    if (m < 0) continue;
    out->mods[m].kind = HF_CELL_WEAPON;
    gun_mods[n_gun_mods++] = m;
    for (int k = 0; k < 8; k++) {
      const uint8_t nb = out->mods[m].nbr[k];
      if (nb != HF_MOD_NONE && out->mods[nb].kind == HF_CELL_ARMOR) out->mods[nb].kind = HF_CELL_ARMOR_HEAVY;
    }
  }

  // Manoeuvring thrusters. A separate kind from an engine on purpose: shooting
  // one off must cost the ship its agility and not its speed, or the player has
  // no way to tell which of the two they just did.
  for (int i = 0; i < a->n_rcs; i++) {
    const int m = module_at_slot(out, a, a->rcs[i].x, a->rcs[i].y);
    if (m >= 0 && out->mods[m].kind != HF_CELL_WEAPON && out->mods[m].kind != HF_CELL_ENGINE) {
      out->mods[m].kind = HF_CELL_RCS;
    }
  }

  // The keel: the centre-line run, one cell wide on a small hull and three on a
  // capital. It is what a ship is built around, it is the toughest thing aboard
  // after the reactor, and it is what the fuse watches — a hull with no spine
  // cannot break in half, which is exactly what was wrong with these.
  {
    const int wide = out->gw >= 13 ? 1 : 0; // cells either side of the centre
    const int mid = gw / 2;
    for (int r = 0; r < gh; r++) {
      for (int dc = -wide; dc <= wide; dc++) {
        const int m = module_at_cell(out, mid + dc, r);
        if (m < 0) continue;
        hf_cell_kind k = (hf_cell_kind)out->mods[m].kind;
        // Plating stays plating: a spine that ran along the very edge of a
        // narrow hull would be armour, and the fuse counts spars.
        if (k == HF_CELL_STRUCTURE || k == HF_CELL_ARMOR) out->mods[m].kind = HF_CELL_SPAR;
      }
    }
    // Restored, because the keel runs the whole length and the nozzles are on
    // the centreline of a narrow hull: without this an engine becomes a spar
    // and the ship loses the one part whose destruction is legible from
    // outside.
    if (out->core_mod >= 0) out->mods[out->core_mod].kind = HF_CELL_REACTOR;
    for (int i = 0; i < n_gun_mods; i++) out->mods[gun_mods[i]].kind = HF_CELL_WEAPON;
    for (int i = 0; i < a->n_engines; i++) {
      const int m = module_at_slot(out, a, a->engines[i].x, a->engines[i].y);
      if (m >= 0 && out->mods[m].kind == HF_CELL_SPAR) out->mods[m].kind = HF_CELL_ENGINE;
    }
    for (int i = 0; i < a->n_rcs; i++) {
      const int m = module_at_slot(out, a, a->rcs[i].x, a->rcs[i].y);
      if (m >= 0 && out->mods[m].kind == HF_CELL_SPAR) out->mods[m].kind = HF_CELL_RCS;
    }
  }

  // A handling room inboard of the mounts, and bunkerage by the nozzles. Both
  // are the generator's own choices and both are here for its reasons: a
  // magazine is the reason a hull can come apart in one hit, and fuel is the
  // reason a ship that is already dying burns.
  {
    int placed = 0;
    for (int i = 0; i < n_gun_mods && placed < 3; i++) {
      const hf_module *w = &out->mods[gun_mods[i]];
      const int inward = w->gx < gw / 2 ? 1 : -1;
      const int m = module_at_cell(out, w->gx + inward, w->gy);
      if (m >= 0 && out->mods[m].kind == HF_CELL_STRUCTURE) {
        out->mods[m].kind = HF_CELL_MAGAZINE;
        placed++;
      }
    }
    int fuelled = 0;
    for (int r = gh - 1; r >= 0 && fuelled < 2; r--) {
      const int m = module_at_cell(out, gw / 2, r);
      if (m >= 0 && out->mods[m].kind == HF_CELL_STRUCTURE) {
        out->mods[m].kind = HF_CELL_FUEL;
        fuelled++;
      }
    }
  }
}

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

  assign_anatomy(out, a);

  // Flight decks, from the same rule the generated hulls use.
  //
  // A drawing says where the plating is, not where the hangar is, so this is
  // taken out of the plating by the ship builder: three rows of straight edge
  // amidships. Without it the drawn hulls had no decks at all, which meant the
  // two capitals in level one — a carrier by class, and the first capital the
  // player meets — could not launch a wing, and a player flying one could not
  // either.
  hf_ship_place_decks_for_class(out);

  out->sprite = hf_sprite_from_surface(ren, a->sprite);
  if (!out->sprite) return false;
  out->sprite_w = a->sprite->w;
  out->sprite_h = a->sprite->h;
  out->world_per_px = out->cell / a->grid.cell;
  // The same lighting surface a generated hull gets, from the same grid: a
  // drawn hull's construction is the cells the drawing was cut into, and the
  // measurement that justified baking it at all — 105% of the brightness
  // gradient living inside modules — was taken on one of these.
  hf_ship_bake_normal(out, ren);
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
