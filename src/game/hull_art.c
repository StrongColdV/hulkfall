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
  const float cell = (float)bh / (float)rows;
  int cols = (int)lroundf((float)bw / cell);
  if (cols < 3) cols = 3;
  if (cols % 2 == 0) cols++; // a hull has a centreline, an even count has no middle
  if (cols > 64) cols = 64;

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
