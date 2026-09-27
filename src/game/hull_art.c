// hull_art.c — see hull_art.h.
#include "hull_art.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The colour of one pixel, whichever way the surface stores it. hf_png_load
// always hands back RGBA32, but a baked sprite arrives in whatever the baker
// allocated, and reading byte 3 of a surface whose bytes are BGRA would give
// the colour instead of the coverage — a hull cut along its blueness.
static void colour_at(const SDL_Surface *s, const SDL_PixelFormatDetails *fmt, int x, int y, uint8_t *r, uint8_t *g,
                      uint8_t *b, uint8_t *a) {
  const uint32_t px = *(const uint32_t *)((const uint8_t *)s->pixels + (size_t)y * s->pitch + (size_t)x * 4);
  SDL_GetRGBA(px, fmt, NULL, r, g, b, a);
}

static uint8_t alpha_at(const SDL_Surface *s, const SDL_PixelFormatDetails *fmt, int x, int y) {
  uint8_t r, g, b, a;
  colour_at(s, fmt, x, y, &r, &g, &b, &a);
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

// ── the shipyard's own sidecar ───────────────────────────────────────────────
//
// The editor exports a JSON description beside the artwork: the class, the
// length, and the mounts the author placed by hand. A hull that comes out of it
// should arrive with all of that rather than with the two lines the older `.txt`
// sidecar carried — and both are read, because both exist: the twelve drawn
// pirate ships predate the editor by a week.
//
// There is no JSON parser here and there will not be one. The file is written by
// one program in one shape, and what is wanted from it is a handful of scalars
// and a list of small objects; a parser would be two hundred lines doing the
// same job less legibly, and a dependency in a project that has none. What this
// cannot find, the older sidecar answers, and what neither answers keeps the
// defaults — which is the contract that matters: a ship loads whether or not the
// editor was ever opened.
static char *read_text_file(const char *path) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  const long size = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (size <= 0 || size > (1 << 20)) { // a megabyte is not a sidecar
    fclose(f);
    return NULL;
  }
  char *text = malloc((size_t)size + 1);
  if (!text) {
    fclose(f);
    return NULL;
  }
  const size_t got = fread(text, 1, (size_t)size, f);
  fclose(f);
  text[got] = 0;
  return text;
}

// Where the value of `key` starts, or NULL. The key is searched for quoted, so a
// key that is a prefix of another cannot answer for it, and the colon has to
// follow — the word "class" inside a description is not the class.
static const char *json_value(const char *text, const char *key) {
  if (!text || !key) return NULL;
  char pat[64];
  snprintf(pat, sizeof pat, "\"%s\"", key);
  const char *p = strstr(text, pat);
  if (!p) return NULL;
  p += strlen(pat);
  while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
  if (*p != ':') return NULL;
  p++;
  while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
  return p;
}

static bool json_string(const char *text, const char *key, char *out, size_t cap) {
  const char *p = json_value(text, key);
  if (!p || *p != '"' || cap == 0) return false;
  p++;
  size_t n = 0;
  while (*p && *p != '"' && n + 1 < cap) {
    if (*p == '\\' && p[1]) p++;
    out[n++] = *p++;
  }
  out[n] = 0;
  return n > 0;
}

static bool json_number(const char *text, const char *key, float *out) {
  const char *p = json_value(text, key);
  if (!p) return false;
  char *end = NULL;
  const float v = strtof(p, &end);
  if (end == p) return false;
  *out = v;
  return true;
}

// The mounts the author placed: `"mounts": [ { "type": "engine", "x": 64, ... } ]`,
// read straight into the hull's own arrays — the same ones the slot file fills
// and the anatomy pass already reads, so a ship from the editor needs no second
// path through the game.
//
// Each object is taken whole and then read on its own, because the editor writes
// the file pretty-printed: an object is four lines, and a search for `"x"` in
// the whole document would answer with the first mount's x for every mount.
static void read_mounts(const char *text, hf_hull_art *a) {
  const char *p = json_value(text, "mounts");
  if (!p || *p != '[') return;
  for (p++; *p && *p != ']'; p++) {
    if (*p != '{') continue;
    // The end of the object is the brace that *closes* it, and finding it by
    // brace depth is the whole of this fix. `strchr(p, '}')` finds the first
    // closing brace in the text, which is the end of the object only while the
    // object has no nested ones — and a mount now carries `"vis": {...}`. Every
    // field after the nested object was therefore invisible: `art` comes after
    // `vis` in the file, so a mount that named its own layer parsed as a mount
    // that does not, the loader took the old cut-out-of-the-drawing path on a
    // hull that no longer has the turret in it, and the symptom was a turret
    // turning *and* a second one left painted on the deck.
    const char *end = p;
    {
      int depth = 0;
      for (const char *q = p; *q; q++) {
        if (*q == '{') depth++;
        else if (*q == '}' && --depth == 0) { end = q; break; }
      }
      if (depth != 0) break;
    }
    // Big enough for the whole object, and that is not a detail: an object
    // longer than this window is *skipped entirely* rather than truncated, so a
    // mount that grew one field too many silently stopped existing. Measured:
    // adding the art patch to three gun mounts took the file from three guns to
    // none, and the only symptom was a ship with no turrets on it.
    char obj[1024];
    const size_t n = (size_t)(end - p) + 1;
    if (n < sizeof obj) {
      memcpy(obj, p, n);
      obj[n] = 0;
      char type[24] = "";
      float x = 0.0f, y = 0.0f, r = 0.0f;
      json_string(obj, "type", type, sizeof type);
      if (json_number(obj, "x", &x) && json_number(obj, "y", &y)) {
        if (!json_number(obj, "r", &r) || r <= 0.0f) r = 6.0f;
        if (!strcmp(type, "engine") && a->n_engines < 8) {
          a->engines[a->n_engines].x = x;
          a->engines[a->n_engines].y = y;
          a->engines[a->n_engines].r = r;
          a->n_engines++;
        } else if (!strcmp(type, "gun") && a->n_guns < 16) {
          // The whole mount, not just where it stands. A hull that declares none
          // of this gets a bare mount with fields of fire from the weapon's table
          // row, which is what every drawing made before this did.
          float bearing = 0.0f, arc = 0.0f, traverse = 0.0f, sep = 0.0f, side = 0.0f, barrels = 0.0f;
          json_number(obj, "bearing", &bearing);
          json_number(obj, "arc", &arc);
          json_number(obj, "traverse", &traverse);
          json_number(obj, "sep", &sep);
          json_number(obj, "side", &side);
          json_number(obj, "barrels", &barrels);
          a->guns[a->n_guns].x = x;
          a->guns[a->n_guns].y = y;
          a->guns[a->n_guns].r = r;
          a->guns[a->n_guns].bearing = bearing;
          a->guns[a->n_guns].arc = arc;
          a->guns[a->n_guns].traverse = traverse;
          a->guns[a->n_guns].sep = sep;
          a->guns[a->n_guns].side = (side > 0.5f) ? 1 : ((side < -0.5f) ? -1 : 0);
          a->guns[a->n_guns].barrels = (barrels >= 2.0f) ? 2 : 1;
          // The mount's own slice of the picture, in sprite pixels. Read but not
          // yet used: the next step cuts these out of the hull sprite and erases
          // them in it, so that a gun can be drawn turning — and so that a gun
          // whose module has been shot off disappears from the hull instead of
          // staying drawn on it.
          {
            const char *vp = json_value(obj, "vis");
            float vx = 0.0f, vy = 0.0f, vw = 0.0f, vh = 0.0f;
            if (vp && *vp == '{') {
              char vobj[192];
              const char *vend = strchr(vp, '}');
              const size_t vn = vend ? (size_t)(vend - vp) + 1 : 0;
              if (vn > 0 && vn < sizeof vobj) {
                memcpy(vobj, vp, vn);
                vobj[vn] = 0;
                json_number(vobj, "x", &vx);
                json_number(vobj, "y", &vy);
                json_number(vobj, "w", &vw);
                json_number(vobj, "h", &vh);
              }
            }
            a->guns[a->n_guns].vis_x = (int)vx;
            a->guns[a->n_guns].vis_y = (int)vy;
            a->guns[a->n_guns].vis_w = (int)vw;
            a->guns[a->n_guns].vis_h = (int)vh;
          }
          // The author's own layer for this mount, if the sheet came apart into
          // one: the rotating part on its own canvas, registered to the hull's
          // coordinates. Preferred over `vis` — the difference is between reading
          // the mount out of the drawing and being handed it.
          a->guns[a->n_guns].art[0] = 0;
          json_string(obj, "art", a->guns[a->n_guns].art, sizeof a->guns[a->n_guns].art);
          a->n_guns++;
        } else if (!strcmp(type, "rcs") && a->n_rcs < 8) {
          a->rcs[a->n_rcs].x = x;
          a->rcs[a->n_rcs].y = y;
          a->rcs[a->n_rcs].r = r;
          a->n_rcs++;
        }
      }
    }
    p = end;
  }
}

int hf_hull_art_load(hf_hull_art_set *set, const char *dir) {
  if (!set) return 0;
  memset(set, 0, sizeof *set);
  return hf_hull_art_add(set, dir);
}

int hf_hull_art_add(hf_hull_art_set *set, const char *dir) {
  if (!set) return 0;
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
    // `NAME.sections.png` is the section map that belongs to `NAME.png`, not a
    // ship of its own. Loaded as artwork it is a hull painted in thirteen flat
    // palette colours — a ship that is nothing but plating, with no nozzles and
    // a silhouette that is a rectangle — and the person who exported it would
    // have no way to tell why the pirates started flying those.
    const size_t nlen = strlen(name);
    if (nlen > 13 && strcmp(name + nlen - 13, ".sections.png") == 0) continue;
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
    //
    // Four paths share one prefix — the directory, a slash, and the ship's name —
    // so the check is on the longest suffix (".sections.png") and everything else
    // is shorter than that.
    char png_path[1024], txt_path[1024], json_path[1024], sec_path[1024];
    const size_t dlen = strlen(dir), flen = strlen(fname);
    const size_t prefix = dlen + 1 + stem;
    if (dlen + flen + 8 >= sizeof png_path || prefix + 14 >= sizeof txt_path) continue;
    memcpy(png_path, dir, dlen);
    png_path[dlen] = '/';
    memcpy(png_path + dlen + 1, fname, flen + 1);
    memcpy(txt_path, png_path, prefix);
    memcpy(txt_path + prefix, ".txt", 5);
    memcpy(json_path, png_path, prefix);
    memcpy(json_path + prefix, ".json", 6);
    memcpy(sec_path, png_path, prefix);
    memcpy(sec_path + prefix, ".sections.png", 14);

    // The class and the length, from the editor's JSON where there is one and
    // from the older two-line sidecar otherwise. The length is not cosmetic: it
    // is the hull's size in the world and the cell size comes off it, so a ship
    // that loads with the wrong one is a ship of the wrong size in every battle
    // it appears in.
    int size_class = 1;
    float length = 60.0f;
    read_sidecar(txt_path, &size_class, &length);
    char *yard = read_text_file(json_path);
    if (yard) {
      char cls[32];
      float v = 0.0f;
      if (json_string(yard, "class", cls, sizeof cls)) size_class = class_from_name(cls);
      if (json_number(yard, "length", &v) && v > 0.0f) length = v;
    }

    hf_hull_art *a = &set->items[set->n];
    // The directory the hull came from, so that a mount's `art` can name a file
    // beside it rather than a path from wherever the game happens to be running.
    snprintf(a->dir, sizeof a->dir, "%s", dir);
    // The mounts the author placed by hand, before anything is loaded, because
    // they are the input the anatomy pass reads and there is no second chance at
    // them once the ship is in the air.
    if (yard) read_mounts(yard, a);
    free(yard);
    if (!hf_png_load(png_path, &a->sprite)) {
      fprintf(stderr, "hull_art: %s will not read; skipped\n", png_path);
      continue;
    }
    if (!hf_hull_grid_build(a->sprite, hf_ship_rows_for_size((hf_size_class)size_class), 0.35f, &a->grid)) {
      fprintf(stderr, "hull_art: %s has nothing opaque; skipped\n", png_path);
      SDL_DestroySurface(a->sprite);
      continue;
    }
    // The author's section map, if the hull was drawn in the editor. Missing is
    // not an error and not a warning: a hull with no map is a hull whose anatomy
    // is guessed from its shape, which is how every drawn hull worked before the
    // editor existed — and the twelve pirate ships still do.
    if (!hf_png_load(sec_path, &a->sections)) a->sections = NULL;
    // The slots, if the tool has been run. Missing is not an error: a hull with
    // no slot file still flies, it just has no nozzles placed on it, and
    // refusing to load the ship over that would be the tail wagging the dog.
    //
    // Read only when the editor's JSON did not place mounts of its own: the two
    // describe the same nozzles, and a hull carrying both would grow a second
    // set of them — the same ship with twice the engines it was drawn with.
    if (a->n_engines + a->n_guns + a->n_rcs == 0) {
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
    if (set->items[i].sections) SDL_DestroySurface(set->items[i].sections);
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
// Which rows of a mount's patch are its barrels, signed: +N the top N rows, −N the
// bottom N, 0 for a mount whose barrels cannot be told from its body.
//
// The rule is the mount's own shape: the *body* is the largest disc that fits
// inside it, and the barrels are what sticks out of that disc. It is the same
// measurement the pivot comes from, which is why it fits every drawn mount —
// a turret's twin barrels and a nest's single one both stick out of their base,
// and neither the collar nor the pocket does.
//
// Found by a 3-4 chamfer over the patch, which is cheap and is done once per
// mount when a hull is loaded.
static int barrel_rows(SDL_Surface *patch, int pivot_x, int pivot_y, float bearing) {
  const int w = patch->w, h = patch->h;
  if (w <= 0 || h <= 0 || (size_t)w * (size_t)h > 512 * 512) return 0;
  static uint8_t solid[512 * 512];
  static int dist[512 * 512];
  const SDL_PixelFormatDetails *fmt = SDL_GetPixelFormatDetails(patch->format);
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      uint8_t cr, cg, cb, ca;
      colour_at(patch, fmt, x, y, &cr, &cg, &cb, &ca);
      solid[y * w + x] = ca >= 32 ? 1 : 0;
    }
  }
  const int INF = 1 << 24;
  for (int q = 0; q < w * h; q++) dist[q] = solid[q] ? INF : 0;
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      const int q = y * w + x;
      if (!solid[q]) continue;
      int best = dist[q];
      if (y > 0) best = (dist[q - w] + 10 < best) ? dist[q - w] + 10 : best;
      if (x > 0) best = (dist[q - 1] + 10 < best) ? dist[q - 1] + 10 : best;
      if (y > 0 && x > 0) best = (dist[q - w - 1] + 14 < best) ? dist[q - w - 1] + 14 : best;
      if (y > 0 && x + 1 < w) best = (dist[q - w + 1] + 14 < best) ? dist[q - w + 1] + 14 : best;
      dist[q] = best;
    }
  }
  for (int y = h - 1; y >= 0; y--) {
    for (int x = w - 1; x >= 0; x--) {
      const int q = y * w + x;
      if (!solid[q]) continue;
      int best = dist[q];
      if (y + 1 < h) best = (dist[q + w] + 10 < best) ? dist[q + w] + 10 : best;
      if (x + 1 < w) best = (dist[q + 1] + 10 < best) ? dist[q + 1] + 10 : best;
      if (y + 1 < h && x + 1 < w) best = (dist[q + w + 1] + 14 < best) ? dist[q + w + 1] + 14 : best;
      if (y + 1 < h && x > 0) best = (dist[q + w - 1] + 14 < best) ? dist[q + w - 1] + 14 : best;
      dist[q] = best;
    }
  }
  int best_r = 0;
  for (int q = 0; q < w * h; q++) {
    if (solid[q] && dist[q] / 10 > best_r) best_r = dist[q] / 10;
  }
  if (best_r < 4) return 0;
  // Barrels point the way the mount was painted; positive is nose-ward (−Y).
  if (cosf(bearing) >= 0.0f) {
    const int cut = pivot_y - best_r;
    return (cut > 0 && cut < h) ? cut : 0;
  }
  const int cut = pivot_y + best_r;
  return (cut > 0 && cut < h) ? -(h - cut) : 0;
}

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

// ── the author's own map ─────────────────────────────────────────────────────
//
// The guesses below are good guesses and they are still guesses: the reactor is
// "the module nearest the middle", the spine is "the centre-line run", the
// magazines are "inboard of the mounts". The shipyard paints a map of what the
// ship is actually made of, one flat colour per kind, and where there is one it
// is not a hint — it is the author saying where the bridge is, and the bridge is
// the module whose loss ends the fight.
//
// The colours are the editor's palette, matched by nearest value rather than by
// exact one: a PNG that has been through any image editor comes back with its
// edges blended, and a map whose every edge pixel is two units off is a map that
// would read as nothing at all.
typedef struct {
  uint8_t r, g, b;
  hf_cell_kind kind;
} hf_section_colour;

static const hf_section_colour HF_SECTION_COLOURS[] = {
  { 0x5b, 0x64, 0x72, HF_CELL_ARMOR },
  { 0x39, 0x40, 0x4c, HF_CELL_ARMOR_HEAVY },
  { 0x7d, 0x6a, 0x52, HF_CELL_STRUCTURE },
  { 0xa2, 0x84, 0x4f, HF_CELL_SPAR },
  { 0xc2, 0x50, 0x3c, HF_CELL_WEAPON },
  { 0x3f, 0x8f, 0x5a, HF_CELL_ENGINE },
  { 0xc9, 0xa2, 0x27, HF_CELL_REACTOR },
  { 0x7a, 0x5c, 0xc0, HF_CELL_BRIDGE },
  { 0xb0, 0x6a, 0x2c, HF_CELL_FUEL },
  { 0x8c, 0x2f, 0x2f, HF_CELL_MAGAZINE },
  { 0x3d, 0x7f, 0xa8, HF_CELL_HANGAR },
  { 0x59, 0xa6, 0xa0, HF_CELL_SENSOR },
  { 0x8a, 0x8f, 0x9e, HF_CELL_RCS },
};

// The kind one pixel of the map means, or HF_CELL_EMPTY where the map says
// nothing — a transparent pixel, or a colour nowhere near the palette, which is
// what a photograph loaded as a section map looks like.
static hf_cell_kind section_kind(const SDL_Surface *s, const SDL_PixelFormatDetails *fmt, int x, int y) {
  if (!s || !fmt || x < 0 || y < 0 || x >= s->w || y >= s->h) return HF_CELL_EMPTY;
  uint8_t r = 0, g = 0, b = 0, a = 0;
  colour_at(s, fmt, x, y, &r, &g, &b, &a);
  if (a < 128) return HF_CELL_EMPTY;
  int best = -1, best_d = 1 << 30;
  for (size_t i = 0; i < SDL_arraysize(HF_SECTION_COLOURS); i++) {
    const int dr = (int)r - HF_SECTION_COLOURS[i].r;
    const int dg = (int)g - HF_SECTION_COLOURS[i].g;
    const int db = (int)b - HF_SECTION_COLOURS[i].b;
    const int d = dr * dr + dg * dg + db * db;
    if (d < best_d) {
      best_d = d;
      best = (int)i;
    }
  }
  // Forty units per channel away from every one of them is not a shade of a
  // section: it is something else wearing the map's shape.
  return best_d <= 4800 ? HF_SECTION_COLOURS[best].kind : HF_CELL_EMPTY;
}

// The palette colour a module kind is painted in, for the tool that writes a
// section map rather than reading one. False for a kind the palette does not
// carry — HF_CELL_EMPTY, which means "nothing here".
bool hf_hull_kind_colour(uint8_t kind, uint8_t *r, uint8_t *g, uint8_t *b) {
  for (size_t i = 0; i < SDL_arraysize(HF_SECTION_COLOURS); i++) {
    if ((uint8_t)HF_SECTION_COLOURS[i].kind != kind) continue;
    if (r) *r = HF_SECTION_COLOURS[i].r;
    if (g) *g = HF_SECTION_COLOURS[i].g;
    if (b) *b = HF_SECTION_COLOURS[i].b;
    return true;
  }
  return false;
}

// Which pixels of a mount's rectangle are the mount, and which are the hull it
// stands on.
//
// This is the difference between a turret that turns and a rectangle of the hull
// that turns with it. The first version of the cut took the whole rectangle the
// author marked as the mount's art and copied it — deck, neighbours, the lot —
// so when the turret came round, so did a slab of plating: duplicated vents,
// half a cabin sliced off at the rectangle's edge, a hard seam where the patch
// ended. The report was "с текстурами башни есть какая-то катастрофа", and it
// was exactly that.
//
// What separates a mount from the deck under it is the mount's own outline: the
// drawing puts a dark contour around every object it draws, and that contour is
// a wall for a fill that starts at the edges of the author's rectangle and only
// walks across bright pixels. Everything the fill cannot reach is inside some
// contour; the component that contains the mount's own pivot is the mount, and
// the rest — a vent box outlined on the deck, a stripe that happens to close on
// itself — is left where it is.
//
// The threshold is luminance and not alpha, and that was the first version's
// mistake: the contour is not a hole in the picture, it is dark paint on top of
// it, so a fill walking every opaque pixel walks straight through the outline
// and swallows the mount. Measured on Filia's barbette: 46375 pixels in the
// rectangle, all opaque, and the first fill "found" none of them.
//
// `out` is the caller's buffer of w*h bytes: 1 for a pixel of the mount, 0 for
// deck. Returns the number of pixels that came out as the mount.
static int mount_pixels(const SDL_Surface *surf, const SDL_PixelFormatDetails *fmt, const SDL_Rect *r, int pivot_x,
                        int pivot_y, uint8_t *out) {
  const int w = r->w, h = r->h;
  if (w <= 0 || h <= 0) return 0;
  enum { WALL_LUMA = 118 };
  memset(out, 0, (size_t)w * (size_t)h);
  // 1 = walked over (deck), 2 = wall, 0 = not reached yet.
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      uint8_t cr, cg, cb, ca;
      colour_at(surf, fmt, r->x + x, r->y + y, &cr, &cg, &cb, &ca);
      const int luma = (cr * 30 + cg * 59 + cb * 11) / 100;
      if (ca < 32 || luma < WALL_LUMA) out[y * w + x] = 2;
    }
  }
  static int queue[512 * 512];
  int tail = 0;
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      const bool border = (x == 0 || y == 0 || x == w - 1 || y == h - 1);
      if (!border || out[y * w + x] != 0) continue;
      out[y * w + x] = 1;
      if (tail < (int)(sizeof queue / sizeof queue[0])) queue[tail++] = y * w + x;
    }
  }
  while (tail > 0) {
    const int at = queue[--tail];
    const int x = at % w, y = at / w;
    static const int DX[4] = {1, -1, 0, 0}, DY[4] = {0, 0, 1, -1};
    for (int k = 0; k < 4; k++) {
      const int nx = x + DX[k], ny = y + DY[k];
      if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
      if (out[ny * w + nx] != 0) continue;
      out[ny * w + nx] = 1;
      if (tail < (int)(sizeof queue / sizeof queue[0])) queue[tail++] = ny * w + nx;
    }
  }
  // The component of what is left that the mount is: the one the pivot is in.
  // The pivot is where the mount turns, so it is inside the mount's own contour
  // by definition — and this is what keeps a vent box outlined on the deck from
  // sailing off with the turret.
  if (pivot_x < 0) pivot_x = 0;
  if (pivot_y < 0) pivot_y = 0;
  if (pivot_x >= w) pivot_x = w - 1;
  if (pivot_y >= h) pivot_y = h - 1;
  int seed = -1;
  // Nearest pixel to the pivot that is inside something: the pivot itself is
  // often on the mount's dark centre, which is a wall.
  for (int radius = 0; radius < w + h && seed < 0; radius++) {
    for (int dy = -radius; dy <= radius && seed < 0; dy++) {
      for (int dx = -radius; dx <= radius && seed < 0; dx++) {
        if (abs(dx) != radius && abs(dy) != radius) continue;
        const int x = pivot_x + dx, y = pivot_y + dy;
        if (x < 0 || y < 0 || x >= w || y >= h) continue;
        if (out[y * w + x] == 0) seed = y * w + x;
      }
    }
  }
  uint8_t *keep = malloc((size_t)w * (size_t)h);
  if (!keep) return 0;
  memset(keep, 0, (size_t)w * (size_t)h);
  int count = 0;
  if (seed >= 0) {
    tail = 0;
    queue[tail++] = seed;
    keep[seed] = 1;
    // Every pixel the fill did not walk over belongs to something the drawing
    // enclosed: the mount's dark body, its shadows, the bright pocket under its
    // barbette. That whole region is one component — the walls are part of it
    // and not barriers between its parts — and the mount is the component the
    // pivot is in. A vent box outlined on the deck is enclosed too, and it is a
    // component of its own, which is why this is a component and not "everything
    // the fill missed".
    while (tail > 0) {
      const int at = queue[--tail];
      const int x = at % w, y = at / w;
      count++;
      static const int DX[4] = {1, -1, 0, 0}, DY[4] = {0, 0, 1, -1};
      for (int k = 0; k < 4; k++) {
        const int nx = x + DX[k], ny = y + DY[k];
        if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
        if (keep[ny * w + nx]) continue;
        if (out[ny * w + nx] == 1) continue; // deck, walked over by the fill
        keep[ny * w + nx] = 1;
        if (tail < (int)(sizeof queue / sizeof queue[0])) queue[tail++] = ny * w + nx;
      }
    }
  }
  memcpy(out, keep, (size_t)w * (size_t)h);
  free(keep);
  if (getenv("HF_MOUNT_TRACE")) {
    // A picture of the decision, because this is a segmentation and a
    // segmentation is judged by looking at it: blue is deck the fill walked
    // over, red is a wall, green is enclosed and kept, black is enclosed and
    // dropped for not being where the mount is.
    static uint8_t vis[512 * 512 * 4];
    for (int i = 0; i < w * h; i++) {
      const uint8_t v = out[i];
      // Kept mount pixels white, deck blue: the decision, not the fill.
      vis[i * 4 + 0] = v ? 240 : 30;
      vis[i * 4 + 1] = v ? 240 : 60;
      vis[i * 4 + 2] = v ? 240 : 200;
      vis[i * 4 + 3] = 255;
    }
    char path[256];
    snprintf(path, sizeof path, ".verify/mount-fill-%d.png", pivot_x);
    SDL_Surface *out_surf = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, vis, w * 4);
    if (out_surf) {
      hf_png_save_rgba(path, out_surf);
      SDL_DestroySurface(out_surf);
    }
  }

  return count;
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

// The author's map has the last word on what the ship is made of — and on what
// the loss of a module means.
//
// Every module samples the map at the centre of its own pixel rectangle, rather
// than by converting its cell into map coordinates. The game's cells come off
// the drawing's bounding box and the editor's grid comes off the file's corner,
// so the two agree only when the author exported with no margin at all; a module
// *is* a patch of the drawing, and the question is what colour that patch is.
//
// Modules the map leaves blank keep what the guesses gave them. A hull with only
// its bridge painted — which is a perfectly reasonable way to author one — is a
// hull with a hand-placed bridge and a sensible rest, and a hull with no map at
// all is exactly the hull the game loaded before the editor existed.
static void apply_sections(hf_ship_design *out, const hf_hull_art *a) {
  const SDL_PixelFormatDetails *fmt = SDL_GetPixelFormatDetails(a->sections->format);
  if (!fmt) return;
  const float sx = a->sprite && a->sprite->w > 0 ? (float)a->sections->w / (float)a->sprite->w : 1.0f;
  const float sy = a->sprite && a->sprite->h > 0 ? (float)a->sections->h / (float)a->sprite->h : 1.0f;

  int n_bridge = 0, n_reactor = 0, n_mapped = 0;
  int reactor_mid = -1, bridge_mid = -1;
  float reactor_d2 = 1e18f, bridge_d2 = 1e18f;
  const float mid_c = (float)out->gw * 0.5f, mid_r = (float)out->gh * 0.5f;
  for (int i = 0; i < out->n_mods; i++) {
    hf_module *m = &out->mods[i];
    const int px = (int)(((float)m->px + (float)m->pw * 0.5f) * sx);
    const int py = (int)(((float)m->py + (float)m->ph * 0.5f) * sy);
    const hf_cell_kind k = section_kind(a->sections, fmt, px, py);
    if (k == HF_CELL_EMPTY) continue;
    m->kind = (uint8_t)k;
    n_mapped++;
    if (k == HF_CELL_BRIDGE) n_bridge++;
    if (k == HF_CELL_REACTOR) n_reactor++;
    const float dc = (float)m->gx + 0.5f - mid_c, dr = (float)m->gy + 0.5f - mid_r;
    const float d2 = dc * dc + dr * dr;
    if (k == HF_CELL_REACTOR && d2 < reactor_d2) {
      reactor_d2 = d2;
      reactor_mid = i;
    }
    if (k == HF_CELL_BRIDGE && d2 < bridge_d2) {
      bridge_d2 = d2;
      bridge_mid = i;
    }
  }
  if (n_mapped == 0) return;

  // The core flags follow the map, and only the map: a hull whose author painted
  // a bridge has a bridge to lose, and the fight ends when that module does. A
  // map that says nothing about cores keeps the flags the guesses set, so being
  // drawn can never make a ship unkillable.
  if (n_bridge > 0 || n_reactor > 0) {
    for (int i = 0; i < out->n_mods; i++) {
      out->mods[i].flags &= (uint8_t)~HF_MODF_CORE;
      const hf_cell_kind k = (hf_cell_kind)out->mods[i].kind;
      if (k == HF_CELL_BRIDGE || k == HF_CELL_REACTOR) out->mods[i].flags |= HF_MODF_CORE;
    }
    // `core_mod` is the reactor in every other path, so it stays one where the
    // map has a reactor; a map with a bridge and no reactor points it at the
    // bridge, which is the module the fight is now about.
    if (reactor_mid >= 0) out->core_mod = reactor_mid;
    else if (bridge_mid >= 0) out->core_mod = bridge_mid;
  }

  if (getenv("HF_DBG_ANATOMY")) {
    fprintf(stderr, "  sections %s: %d of %d modules mapped, %d bridge, %d reactor, core %d\n", a->name, n_mapped,
            out->n_mods, n_bridge, n_reactor, out->core_mod);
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

  // The hull's own mounts, when the drawing declares them.
  //
  // `world_per_px` is the bridge between the drawing and the world: a barrel
  // separation measured in the picture has to become a separation in metres, or
  // the two muzzles of a twin turret would be as far apart as the file happens
  // to be detailed. It is settled here rather than read from the design below,
  // because the mounts are needed before the anatomy pass has anything to say.
  {
    const float world_per_px = out->cell / (a->grid.cell > 0.0f ? a->grid.cell : 1.0f);
    // The drawing's own centre, and it is the *sprite's* centre rather than the
    // grid's. They are the same only when the grid divides the picture exactly,
    // and on Filia it does not: her grid is eleven cells of 39.6 px, which is
    // 435.6 px across a 384-px picture, so the grid's mid-point sits 25.8 px to
    // the right of the middle of the art.
    //
    // Everything measured from that mid-point was therefore 25.8 px — three world
    // units — to the left of where it is drawn: the engine fixtures, the
    // manoeuvring thrusters, and the mounts. On the turret that is exactly the
    // report "the turret is shifted left", and it is why the patch did not sit in
    // its own barbette no matter what was done to its pivot.
    const float mid_x = (float)a->sprite->w * 0.5f;
    const float mid_y = (float)a->sprite->h * 0.5f;
    out->n_hardpoints = 0;
    for (int i = 0; i < a->n_guns && out->n_hardpoints < HF_HARDPOINT_MAX; i++) {
      if (a->guns[i].arc <= 0.0f) continue; // a mount with no declared field of fire
      const int m = module_at_slot(out, a, a->guns[i].x, a->guns[i].y);
      if (m < 0) continue;
      hf_hardpoint *hp = &out->hardpoints[out->n_hardpoints++];
      hp->side = (int8_t)a->guns[i].side;
      hp->bearing = a->guns[i].bearing;
      hp->arc = a->guns[i].arc;
      hp->traverse = a->guns[i].traverse;
      hp->barrels = (uint8_t)(a->guns[i].barrels >= 2 ? 2 : 1);
      hp->sep = a->guns[i].sep * world_per_px;
      hp->mod = (int8_t)m;
      out->mount_wx[out->n_hardpoints - 1] = (a->guns[i].x - mid_x) * world_per_px;
      out->mount_wy[out->n_hardpoints - 1] = (a->guns[i].y - mid_y) * world_per_px;
    }
    // The engines and the manoeuvring thrusters, in the same frame: the drawing
    // is centred on its own bounding box and a cell of the grid is `cell` world
    // units, so a mount's pixel position becomes a position on the ship.
    {
      out->n_fixtures = 0;
      for (int i = 0; i < a->n_engines && out->n_fixtures < HF_FIXTURE_MAX; i++) {
        out->fixtures[out->n_fixtures].wx = (a->engines[i].x - mid_x) * world_per_px;
        out->fixtures[out->n_fixtures].wy = (a->engines[i].y - mid_y) * world_per_px;
        out->fixtures[out->n_fixtures].radius = a->engines[i].r * world_per_px;
        out->fixtures[out->n_fixtures].kind = HF_FIX_ENGINE;
        out->n_fixtures++;
      }
      for (int i = 0; i < a->n_rcs && out->n_fixtures < HF_FIXTURE_MAX; i++) {
        out->fixtures[out->n_fixtures].wx = (a->rcs[i].x - mid_x) * world_per_px;
        out->fixtures[out->n_fixtures].wy = (a->rcs[i].y - mid_y) * world_per_px;
        out->fixtures[out->n_fixtures].radius = a->rcs[i].r * world_per_px;
        out->fixtures[out->n_fixtures].kind = HF_FIX_RCS;
        out->n_fixtures++;
      }
    }

    if (getenv("HF_DBG_ANATOMY")) {
      fprintf(stderr, "  mounts %s: %d declared, %d fixtures\n", a->name, out->n_hardpoints, out->n_fixtures);
      for (int i = 0; i < a->n_guns; i++) {
        if (a->guns[i].vis_w <= 0) continue;
        fprintf(stderr, "    art patch %d: %d,%d %dx%d (mount at %.0f,%.0f)\n", i, a->guns[i].vis_x, a->guns[i].vis_y,
                a->guns[i].vis_w, a->guns[i].vis_h, (double)a->guns[i].x, (double)a->guns[i].y);
      }
      for (int i = 0; i < out->n_hardpoints; i++) {
        fprintf(stderr, "    mount %d: side %d, bearing %.2f, arc %.2f, traverse %.2f, %d barrel(s), module %d\n", i,
                out->hardpoints[i].side, (double)out->hardpoints[i].bearing, (double)out->hardpoints[i].arc,
                (double)out->hardpoints[i].traverse, out->hardpoints[i].barrels, out->hardpoints[i].mod);
      }
    }
  }

  // The author's own map, when the hull carries one, replaces as much of that as
  // it covers.
  if (a->sections) apply_sections(out, a);

  // Flight decks, from the same rule the generated hulls use.
  //
  // A drawing says where the plating is, not where the hangar is, so this is
  // taken out of the plating by the ship builder: three rows of straight edge
  // amidships. Without it the drawn hulls had no decks at all, which meant the
  // two capitals in level one — a carrier by class, and the first capital the
  // player meets — could not launch a wing, and a player flying one could not
  // either.
  // A hull that declares its own mounts has said what it carries, and the deck
  // guess is for the hulls that have not.
  //
  // `hf_ship_place_decks_for_class` reads three straight rows of edge amidships
  // and calls it a flight deck — a good guess about a drawing nobody has
  // described, and a wrong one about a ship whose sheet lists its armament as
  // three guns and nothing else. The player's own words: "у корабля ещё не
  // должно быть истребителей". So a declared hull keeps what its section map
  // says, and a hull with no map and no mounts keeps the guess that has always
  // carried the pirate carriers.
  if (out->n_hardpoints == 0) hf_ship_place_decks_for_class(out);

  // The mounts' own art, cut out of the drawing before the hull is wrapped.
  //
  // Two things happen here and they have to happen together: the patch is copied
  // out, and the same rectangle is erased in the hull. Erasing is what makes a
  // turret *turn* — the hull underneath must not still have the old one painted
  // on it — and it is also what makes a shot-off mount disappear from the ship
  // instead of staying drawn on it.
  //
  // On by default, and it was behind a switch only while the drawing half was
  // being built: with the patch cut and nothing drawing it, the ship would simply
  // have no turret at all. `HF_MOUNT_ART=0` turns it off, which is how the two
  // halves of a frame are taken.
  {
    const bool cut = !getenv("HF_MOUNT_ART") || getenv("HF_MOUNT_ART")[0] != '0';
    for (int i = 0; i < HF_HARDPOINT_MAX; i++) {
      out->mount_surf[i] = NULL;
      out->mount_art[i] = NULL;
      out->mount_pivot_x[i] = out->mount_pivot_y[i] = 0;
      out->mount_art_w[i] = out->mount_art_h[i] = 0;
      out->mount_reach[i] = 0;
      out->mount_barrel_px[i] = 0;
    }
    if (cut) {
      // The drawing as it arrived. Every patch is copied out of this and every
      // repair is cloned from it, so no mount is ever cut out of a hole another
      // mount's repair has already filled.
      SDL_Surface *orig = SDL_DuplicateSurface(a->sprite);
      const SDL_PixelFormatDetails *ofmt = orig ? SDL_GetPixelFormatDetails(orig->format) : NULL;
      SDL_Rect taken[HF_HARDPOINT_MAX];
      // What each mount took out of the hull, as a silhouette: one byte per pixel
      // of that mount's rectangle. Static rather than on the stack because eight
      // of them at the largest rectangle the format allows is two megabytes, and
      // this runs while a level is being built.
      static uint8_t holes[HF_HARDPOINT_MAX][512 * 512];
      // The silhouette of the patch being taken out, one byte per pixel of its
      // rectangle. Shared by both ways of getting a patch — cut out of the hull
      // or read from the author's own layer — because both have to erase the
      // same shape out of the hull and both are repaired the same way after.
      static uint8_t mine[512 * 512];
      int n_taken = 0;
      for (int i = 0; orig && ofmt && i < a->n_guns && i < HF_HARDPOINT_MAX; i++) {
        // The author's own layer for this mount, when the sheet came apart into
        // one. There is no rectangle to cut and no silhouette to segment out of
        // the artwork: the patch is the file, and its own alpha says which pixels
        // are the mount.
        //
        // The hull underneath is still erased, with the same repair as below.
        // This used to be skipped on the argument that the two-sheet pipeline
        // hands over a hull with its barbettes already empty — and `FILIA.png`,
        // the artist's finished drawing, is not that file. Nothing said so, and
        // the ship carried a second copy of every gun: a still one baked into the
        // hull and a turning one drawn on top of it. Measured on her turret, the
        // patch and the hull's own turret overlap in 27504 pixels and agree in
        // five of them, which is exactly what one gun drawn twice at slightly
        // different sizes looks like. Doing the erase here means the file that
        // gets shipped cannot be the wrong export.
        if (a->guns[i].art[0]) {
          char path[512];
          snprintf(path, sizeof path, "%s/%s", a->dir, a->guns[i].art);
          SDL_Surface *layer = NULL;
          if (hf_png_load(path, &layer) && layer) {
            int hp = -1;
            for (int k = 0; k < out->n_hardpoints; k++) {
              const hf_module *m = &out->mods[out->hardpoints[k].mod];
              const int mpx = (int)((float)m->px + (float)m->pw * 0.5f);
              const int mpy = (int)((float)m->py + (float)m->ph * 0.5f);
              if (abs(mpx - (int)a->guns[i].x) <= (int)a->grid.cell &&
                  abs(mpy - (int)a->guns[i].y) <= (int)a->grid.cell) {
                hp = k;
                break;
              }
            }
            // The layer is a canvas of its own, so the patch is its opaque
            // rectangle and the pivot is measured from that rectangle's corner.
            SDL_Rect ob = {layer->w, layer->h, -1, -1};
            const SDL_PixelFormatDetails *lfmt = SDL_GetPixelFormatDetails(layer->format);
            for (int y = 0; lfmt && y < layer->h; y++) {
              for (int x = 0; x < layer->w; x++) {
                uint8_t cr, cg, cb, ca;
                colour_at(layer, lfmt, x, y, &cr, &cg, &cb, &ca);
                if (ca < 32) continue;
                if (x < ob.x) ob.x = x;
                if (y < ob.y) ob.y = y;
                if (x > ob.w) ob.w = x;
                if (y > ob.h) ob.h = y;
              }
            }
            if (hp >= 0 && ob.w >= ob.x && ob.h >= ob.y) {
              SDL_Rect from = {ob.x, ob.y, ob.w - ob.x + 1, ob.h - ob.y + 1};
              SDL_Surface *patch = SDL_CreateSurface(from.w, from.h, SDL_PIXELFORMAT_RGBA32);
              if (patch && SDL_BlitSurface(layer, &from, patch, NULL)) {
                out->mount_surf[hp] = patch;
                out->mount_art[hp] = hf_sprite_from_surface(ren, patch);
                out->mount_pivot_x[hp] = (int16_t)(a->guns[i].x - (float)from.x);
                out->mount_pivot_y[hp] = (int16_t)(a->guns[i].y - (float)from.y);
                out->mount_art_w[hp] = (int16_t)from.w;
                out->mount_art_h[hp] = (int16_t)from.h;
                out->mount_barrel_px[hp] = (int16_t)barrel_rows(patch, out->mount_pivot_x[hp],
                                                               out->mount_pivot_y[hp], a->guns[i].bearing);
                const float bearing = out->hardpoints[hp].bearing;
                const float dx = sinf(bearing), dy = -cosf(bearing);
                float reach = 0.0f;
                for (int py = 0; py < patch->h; py++) {
                  for (int px = 0; px < patch->w; px++) {
                    uint8_t cr, cg, cb, ca;
                    colour_at(patch, SDL_GetPixelFormatDetails(patch->format), px, py, &cr, &cg, &cb, &ca);
                    if (ca < 96) continue;
                    const float proj = ((float)px - (float)out->mount_pivot_x[hp]) * dx +
                                       ((float)py - (float)out->mount_pivot_y[hp]) * dy;
                    if (proj > reach) reach = proj;
                  }
                }
                out->mount_reach[hp] = (int16_t)reach;
                // Out of the hull, and left in the patch. The repair pass below
                // then puts deck where the mount was, so a mount that is shot
                // off leaves a deck and not a hole through the ship.
                bool any = false;
                const SDL_PixelFormatDetails *pfmt = SDL_GetPixelFormatDetails(patch->format);
                for (int py = 0; py < from.h; py++) {
                  for (int px = 0; px < from.w; px++) {
                    uint8_t cr, cg, cb, ca;
                    colour_at(patch, pfmt, px, py, &cr, &cg, &cb, &ca);
                    const bool is_mount = ca >= 32;
                    mine[py * from.w + px] = is_mount ? 1 : 0;
                    if (!is_mount) continue;
                    any = true;
                    SDL_WriteSurfacePixel(a->sprite, from.x + px, from.y + py, 0, 0, 0, 0);
                  }
                }
                if (any && n_taken < HF_HARDPOINT_MAX) {
                  taken[n_taken] = from;
                  memcpy(holes[n_taken], mine, (size_t)from.w * (size_t)from.h);
                  n_taken++;
                }
              } else if (patch) {
                SDL_DestroySurface(patch);
              }
            }
            SDL_DestroySurface(layer);
          } else {
            fprintf(stderr, "hull_art: mount %d names %s, which will not read\n", i, a->guns[i].art);
          }
          continue;
        }
        if (a->guns[i].vis_w <= 0 || a->guns[i].vis_h <= 0) continue;
        // A mount that names the author's own layer never reaches here, because
        // that branch `continue`s above. The guard stays anyway, and it is not
        // decoration: this block *cuts pixels out of the hull*, and the whole
        // point of the two-sheet pipeline is that the author's drawing is not
        // touched — `FILIA.png` is already the turretless hull, and cutting her
        // `vis` rectangle out of it a second time takes a rectangle of deck with
        // it. A mount that carries both an `art` file and a `vis` rectangle is
        // therefore read as the file, and the rectangle is not cut.
        if (a->guns[i].art[0]) continue;
        // The patch belongs to the mount that stands there, and a hull whose
        // mounts were dropped (no field of fire declared) has nothing to cut for.
        int hp_index = -1;
        for (int k = 0; k < out->n_hardpoints; k++) {
          const hf_module *m = &out->mods[out->hardpoints[k].mod];
          const int mpx = (int)((float)m->px + (float)m->pw * 0.5f);
          const int mpy = (int)((float)m->py + (float)m->ph * 0.5f);
          if (abs(mpx - (int)a->guns[i].x) <= (int)a->grid.cell && abs(mpy - (int)a->guns[i].y) <= (int)a->grid.cell) {
            hp_index = k;
            break;
          }
        }
        if (hp_index < 0) continue;
        SDL_Surface *patch = SDL_CreateSurface(a->guns[i].vis_w, a->guns[i].vis_h,
                                               SDL_PIXELFORMAT_RGBA32);
        if (!patch) continue;
        SDL_Rect src = {a->guns[i].vis_x, a->guns[i].vis_y, a->guns[i].vis_w, a->guns[i].vis_h};
        if (!SDL_BlitSurface(orig, &src, patch, NULL)) {
          SDL_DestroySurface(patch);
          continue;
        }
        // Which of those pixels are the mount. Everything else in the rectangle
        // is the deck it stands on and must stay where it is: see mount_pixels.
        if ((size_t)a->guns[i].vis_w * (size_t)a->guns[i].vis_h > sizeof mine) {
          SDL_DestroySurface(patch);
          continue;
        }
        const int pivot_px = (int)a->guns[i].x - src.x;
        const int pivot_py = (int)a->guns[i].y - src.y;
        const int n_mine = mount_pixels(orig, ofmt, &src, pivot_px, pivot_py, mine);
        if (getenv("HF_MOUNT_TRACE")) {
          int opaque = 0;
          for (int py = 0; py < src.h; py++) {
            for (int px = 0; px < src.w; px++) {
              uint8_t cr, cg, cb, ca;
              colour_at(orig, ofmt, src.x + px, src.y + py, &cr, &cg, &cb, &ca);
              if (ca >= 32) opaque++;
            }
          }
          printf("hull_art: mount %d rect %d,%d %dx%d: %d opaque, %d enclosed\n", i, src.x, src.y, src.w, src.h,
                 opaque, n_mine);
        }
        if (n_mine <= 0) {
          // Nothing enclosed by an outline: the author's rectangle is the mount
          // and there is no deck to tell apart (a hull drawn before any of this,
          // or a mount marked with a rectangle around the whole thing).
          SDL_DestroySurface(patch);
          continue;
        }
        for (int py = 0; py < src.h; py++) {
          for (int px = 0; px < src.w; px++) {
            if (mine[py * src.w + px]) {
              // Out of the hull, and it stays in the patch.
              SDL_WriteSurfacePixel(a->sprite, src.x + px, src.y + py, 0, 0, 0, 0);
              continue;
            }
            // Deck: out of the patch, and left alone in the hull.
            SDL_WriteSurfacePixel(patch, px, py, 0, 0, 0, 0);
          }
        }
        memcpy(holes[n_taken], mine, (size_t)src.w * (size_t)src.h);
        out->mount_surf[hp_index] = patch;
        out->mount_art[hp_index] = hf_sprite_from_surface(ren, patch);
        out->mount_pivot_x[hp_index] = (int16_t)(a->guns[i].x - (float)a->guns[i].vis_x);
        out->mount_pivot_y[hp_index] = (int16_t)(a->guns[i].y - (float)a->guns[i].vis_y);
        out->mount_art_w[hp_index] = (int16_t)a->guns[i].vis_w;
        out->mount_art_h[hp_index] = (int16_t)a->guns[i].vis_h;
        out->mount_barrel_px[hp_index] = (int16_t)barrel_rows(patch, out->mount_pivot_x[hp_index],
                                                             out->mount_pivot_y[hp_index], out->hardpoints[hp_index].bearing);
        // Development only, and it is the other half of the two-sheet pipeline:
        // `HF_DUMP_MOUNT_ART=<dir>` writes the mount out as the author's own
        // layer — on a canvas the size of the hull, at the coordinates the hull
        // uses — so that a hull drawn as one picture can be separated once,
        // offline, and loaded as layers ever after. See tools/filia-layers.py.
        {
          const char *dump = getenv("HF_DUMP_MOUNT_ART");
          if (dump && *dump) {
            SDL_Surface *canvas = SDL_CreateSurface(a->sprite->w, a->sprite->h, SDL_PIXELFORMAT_RGBA32);
            if (canvas) {
              SDL_Rect at = {src.x, src.y, patch->w, patch->h};
              SDL_BlitSurface(patch, NULL, canvas, &at);
              char path[512];
              snprintf(path, sizeof path, "%s/mount-%d.png", dump, hp_index);
              hf_png_save_rgba(path, canvas);
              fprintf(stderr, "hull_art: wrote %s (%dx%d at %d,%d)\n", path, patch->w, patch->h, src.x, src.y);
              SDL_DestroySurface(canvas);
            }
          }
        }
        // And how far the barrels stick out of the pivot, along the bearing the
        // mount was drawn on: the longest opaque pixel of the patch in that
        // direction. This is the muzzle, and it is a measurement of the drawing
        // because the drawing is the only thing that knows where the barrels end
        // — a nest's art faces aft-outward, so its barrels are not at the top of
        // its patch and the flash would otherwise leave the wrong corner.
        {
          const float bearing = out->hardpoints[hp_index].bearing;
          const float dx = sinf(bearing), dy = -cosf(bearing);
          float reach = 0.0f;
          for (int py = 0; py < patch->h; py++) {
            for (int px = 0; px < patch->w; px++) {
              uint8_t cr, cg, cb, ca;
              colour_at(patch, SDL_GetPixelFormatDetails(patch->format), px, py, &cr, &cg, &cb, &ca);
              if (ca < 96) continue;
              const float proj = ((float)px - (float)out->mount_pivot_x[hp_index]) * dx +
                                 ((float)py - (float)out->mount_pivot_y[hp_index]) * dy;
              if (proj > reach) reach = proj;
            }
          }
          out->mount_reach[hp_index] = (int16_t)reach;
        }
        taken[n_taken++] = src;
      }

      // And put the deck back where the mount was.
      //
      // This is the half that is easy to forget and impossible not to see: the
      // hull now has a mount-shaped hole in it, and the moment the mount turns
      // — which is the whole point of cutting it out — empty space opens in the
      // middle of the ship. What has to be under a turret is the deck it stands
      // on, and the drawing does not contain a turretless version of itself to
      // take it from.
      //
      // The hole is the mount's own silhouette and not the author's rectangle,
      // which is why the repair is a silhouette-shaped patch rather than a slab:
      // the deck inside that rectangle never left, so there is nothing to put
      // back there, and no straight edge to see.
      //
      // So it is cloned, not invented: the same rectangle, shifted along the
      // hull by its own height, which on a drawn hull is more of the same
      // plating. The shift is below the hole by preference and above it when
      // another mount's hole is in the way, and the clone is bounded by three
      // rules that together keep it honest:
      //
      //   - it is read from the untouched original, never from a repair;
      //   - where the shifted source is transparent the pixel is left alone,
      //     which is what keeps the repair inside the ship's silhouette;
      //   - where the shifted source is transparent but a module owns the
      //     pixel, the deck is still there — the source band ran out of hull
      //     before the hole did — and it is filled with the colour sampled just
      //     outside the hole. Without this the clone leaves a transparent notch
      //     along the hull's edge, which is the same bug at a smaller size.
      for (int t = 0; t < n_taken; t++) {
        const SDL_Rect r = taken[t];
        // The fill is a *rim fill*, not a clone from a band of plating next door.
        //
        // It used to read the same rectangle shifted by its own height and
        // mirrored about the edge — which does put real plating under the mount,
        // and on a hull whose deck is not uniform, which is every drawn hull, the
        // band it read is a different colour from the place it lands in. Measured
        // on Filia: a pale blotch the size of a mount showed around every gun, and
        // a patch that covers the hole *exactly* still leaves a fringe of it at
        // the seam, because the hull and the patch are rasterised separately. The
        // word for it was "a halo".
        //
        // So the hole is filled from its own rim inward: every pass, each empty
        // pixel takes the average of the neighbours that are already known, and
        // the known set grows by one pixel per pass. What that produces is the
        // continuation of the plating the hole was cut into, which is exactly what
        // has to be under a mount. It is laid down a little darker than its
        // surroundings, so the deck reads as deck *under* something.
        const int pad = 6;
        const int ox = (r.x - pad < 0) ? 0 : r.x - pad;
        const int oy = (r.y - pad < 0) ? 0 : r.y - pad;
        const int rx = (r.x + r.w + pad > a->sprite->w) ? a->sprite->w : r.x + r.w + pad;
        const int ry = (r.y + r.h + pad > a->sprite->h) ? a->sprite->h : r.y + r.h + pad;
        const int lw = rx - ox, lh = ry - oy;
        if (lw <= 0 || lh <= 0 || (size_t)lw * (size_t)lh > sizeof mine) continue;
        const SDL_PixelFormatDetails *sfmt = SDL_GetPixelFormatDetails(a->sprite->format);
        // known: 1 where the sprite has a colour this hole can be grown from —
        // everything in the window that is not this mount's own silhouette and is
        // still opaque. Read from the sprite rather than from `orig`, so a mount
        // that has already been taken out is not used as a source for this one.
        static uint8_t known[512 * 512];
        int left = 0;
        for (int y = 0; y < lh; y++) {
          for (int x = 0; x < lw; x++) {
            const int sx = ox + x, sy = oy + y;
            const bool in_hole = (sx >= r.x && sx < r.x + r.w && sy >= r.y && sy < r.y + r.h) &&
                                 holes[t][(sy - r.y) * r.w + (sx - r.x)];
            uint8_t cr, cg, cb, ca;
            colour_at(a->sprite, sfmt, sx, sy, &cr, &cg, &cb, &ca);
            const int q = y * lw + x;
            known[q] = (!in_hole && ca >= 96) ? 1 : 0;
            if (in_hole) left++;
          }
        }
        for (int pass = 0; left > 0 && pass < 4096; pass++) {
          int done = 0;
          memset(mine, 0, (size_t)lw * (size_t)lh);
          for (int y = 0; y < lh; y++) {
            for (int x = 0; x < lw; x++) {
              const int q = y * lw + x;
              if (known[q]) continue;
              // Only the hole. Everything else that is not known is *space* — the
              // pixels outside the ship's silhouette — and a fill that grows into
              // those paints a dark blob beside the hull. Measured: it did, a
              // purple-grey patch the size of a fist, and it was the second
              // version of this pass.
              const int sx = ox + x, sy = oy + y;
              const bool in_hole = (sx >= r.x && sx < r.x + r.w && sy >= r.y && sy < r.y + r.h) &&
                                   holes[t][(sy - r.y) * r.w + (sx - r.x)];
              if (!in_hole) continue;
              int sr = 0, sg = 0, sb = 0, n = 0;
              for (int dy2 = -1; dy2 <= 1; dy2++) {
                for (int dx2 = -1; dx2 <= 1; dx2++) {
                  const int nx = x + dx2, ny = y + dy2;
                  if (nx < 0 || ny < 0 || nx >= lw || ny >= lh) continue;
                  const int nq = ny * lw + nx;
                  if (!known[nq]) continue;
                  uint8_t cr, cg, cb, ca;
                  colour_at(a->sprite, sfmt, ox + nx, oy + ny, &cr, &cg, &cb, &ca);
                  sr += cr;
                  sg += cg;
                  sb += cb;
                  n++;
                }
              }
              if (!n) continue;
              // Written into the sprite at once, and that is safe: nothing in this
              // pass reads a pixel unless `known` says so, and this one is only
              // marked known after the pass. So the front moves exactly one pixel
              // per pass and the fill has no direction of its own.
              SDL_WriteSurfacePixel(a->sprite, ox + x, oy + y, (uint8_t)(sr / n * 86 / 100),
                                    (uint8_t)(sg / n * 86 / 100), (uint8_t)(sb / n * 86 / 100), 255);
              mine[q] = 1;
              done++;
              left--;
            }
          }
          if (!done) break;
          for (int q = 0; q < lw * lh; q++) {
            if (mine[q]) known[q] = 1;
          }
        }
      }
      if (orig) SDL_DestroySurface(orig);
    }
  }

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
