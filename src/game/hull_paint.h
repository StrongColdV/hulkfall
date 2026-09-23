// hull_paint.h — the baked artwork of a generated hull.
#ifndef HF_HULL_PAINT_H
#define HF_HULL_PAINT_H

#include <SDL3/SDL.h>
#include <stdbool.h>

#include "game/ship.h"

// Paints `d`'s sprite from its own grid and silhouette, and installs it as
// d->sprite. The design's geometry — halfw, the cell grid, the module table —
// is read, never written: this is art, and the destruction model must not be
// able to tell which painter ran.
//
// Deterministic per design: every random number comes from a stream seeded from
// d->seed, so a hull looks the same on every machine and in every run, and no
// cosmetic decision can reach the battle's RNG.
bool hf_hull_paint(hf_ship_design *d, SDL_Renderer *ren);

// How many canvas pixels per sprite pixel the painter uses, for a hull of this
// grid. Exposed because the bake's cost is proportional to it squared and the
// self-test measures the bake.
int hf_hull_paint_supersample(const hf_ship_design *d);

#endif // HF_HULL_PAINT_H
