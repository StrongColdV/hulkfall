// spatial.h — a uniform hash grid over world space.
//
// Two jobs in this game need "what is near this point": picking the nearest
// target for an auto-firing weapon, and testing hundreds of projectiles
// against hundreds of hulls. Both are O(n) with a linear scan, and both are
// called several times per tick, so the scan is what decides whether the game
// scales. At the sizes milestone 4 and 5 aim for it would not.
//
// The grid is rebuilt from scratch every tick rather than maintained
// incrementally. Rebuilding a few hundred entries is far cheaper than tracking
// removals correctly, and it cannot drift out of sync with the entities.
#ifndef HF_SPATIAL_H
#define HF_SPATIAL_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
  float cell;    // bucket size in world units
  int n_buckets; // power of two
  int *head;     // per bucket: first item index, or -1
  int *next;     // per item: next item in the same bucket, or -1
  int n_items;
  int mask;
  // A hash sends several distinct cells to the same bucket, so a box scan
  // reaches some buckets more than once. Stamping each bucket with the current
  // query id skips the repeats in constant time; without it the deduplication
  // is a linear scan of the results and the whole index is pointless.
  uint32_t *stamp;
  uint32_t query_id;
} hf_spatial;

// `max_items` must cover every entity ever inserted before the next clear.
bool hf_spatial_init(hf_spatial *s, float cell, int n_buckets, int max_items);
void hf_spatial_free(hf_spatial *s);

// Drops every entry but keeps the allocation.
void hf_spatial_clear(hf_spatial *s);

// `index` is the caller's own identifier for the entity — an index into its
// own array. The grid stores nothing else, so it cannot go stale.
void hf_spatial_insert(hf_spatial *s, int index, float x, float y);

// Collects every index whose bucket lies within `radius` of the point, up to
// `cap`. Bucket-level, so the caller must still check real distances; the
// return value is how many were written.
int hf_spatial_query(const hf_spatial *s, float x, float y, float radius, int *out, int cap);

#endif // HF_SPATIAL_H
