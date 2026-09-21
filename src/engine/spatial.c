// spatial.c — see spatial.h.
#include "spatial.h"

#include <stdlib.h>
#include <string.h>

static inline int bucket_of(const hf_spatial *s, int cx, int cy) {
  // Two large primes, XORed: the standard spatial-hash mixing. Any cheap hash
  // works — the point is only to spread neighbouring cells apart.
  const unsigned h = (unsigned)(cx * 73856093) ^ (unsigned)(cy * 19349663);
  return (int)(h & (unsigned)s->mask);
}

bool hf_spatial_init(hf_spatial *s, float cell, int n_buckets, int max_items) {
  memset(s, 0, sizeof *s);
  if (cell <= 0.0f || n_buckets < 2 || max_items < 1) return false;
  // A power of two lets the hash use a mask instead of a modulo.
  int nb = 2;
  while (nb < n_buckets) nb <<= 1;

  s->cell = cell;
  s->n_buckets = nb;
  s->mask = nb - 1;
  s->head = malloc((size_t)nb * sizeof(int));
  s->next = malloc((size_t)max_items * sizeof(int));
  s->stamp = calloc((size_t)nb, sizeof(uint32_t));
  if (!s->head || !s->next || !s->stamp) {
    hf_spatial_free(s);
    return false;
  }
  for (int i = 0; i < nb; i++) s->head[i] = -1;
  s->n_items = 0;
  s->query_id = 0;
  return true;
}

void hf_spatial_free(hf_spatial *s) {
  free(s->head);
  free(s->next);
  free(s->stamp);
  memset(s, 0, sizeof *s);
}

void hf_spatial_clear(hf_spatial *s) {
  memset(s->head, 0xFF, (size_t)s->n_buckets * sizeof(int));
  s->n_items = 0;
}

void hf_spatial_insert(hf_spatial *s, int index, float x, float y) {
  if (!s->head || index < 0) return;
  const int cx = (int)(x >= 0.0f ? x / s->cell : x / s->cell - 1.0f);
  const int cy = (int)(y >= 0.0f ? y / s->cell : y / s->cell - 1.0f);
  const int b = bucket_of(s, cx, cy);
  s->next[index] = s->head[b];
  s->head[b] = index;
  s->n_items++;
}

int hf_spatial_query(const hf_spatial *s, float x, float y, float radius, int *out, int cap) {
  if (!s->head || radius <= 0.0f || cap <= 0) return 0;

  const int x0 = (int)((x - radius) / s->cell) - 1;
  const int x1 = (int)((x + radius) / s->cell) + 1;
  const int y0 = (int)((y - radius) / s->cell) - 1;
  const int y1 = (int)((y + radius) / s->cell) + 1;

  // The caller's grid is const to it; the stamp is bookkeeping, not content.
  hf_spatial *m = (hf_spatial *)s;
  m->query_id++;

  int n = 0;
  for (int cy = y0; cy <= y1; cy++) {
    for (int cx = x0; cx <= x1; cx++) {
      const int b = bucket_of(s, cx, cy);
      if (m->stamp[b] == m->query_id) continue;
      m->stamp[b] = m->query_id;
      for (int i = s->head[b]; i != -1; i = s->next[i]) {
        if (n < cap) out[n++] = i;
      }
    }
  }
  return n;
}
