// debris.h — the pieces that come off.
//
// When a hit cuts a section loose (see damage.h), the pixels of that section
// are already sitting in the parent's artwork. Cutting them out and giving
// them a body of their own is what makes the wreckage look like the ship it
// came from: the plating, the panel lines and the faction colours are the real
// ones, because they are the same pixels.
//
// A body is a rigid thing with position, spin and a lifetime. It inherits the
// parent's velocity, gets kicked away from the hull along the line from the
// centre to its own centroid, and tumbles. Anything still on fire keeps
// trailing smoke for as long as it lasts.
#ifndef HF_DEBRIS_H
#define HF_DEBRIS_H

#include "engine/core.h"
#include "engine/gfx.h"
#include "game/damage.h"
#include "game/fx.h"

// A ceiling rather than a target. When it is reached the body with the least
// life left is recycled, so the field keeps the freshest wreckage and the
// memory never grows.
#define HF_DEBRIS_MAX 384

typedef struct {
  bool alive;
  float x, y, rot;
  float vx, vy, ang_vel;
  hf_sprite *sprite;
  float world_per_px;
  float life, life_max;
  float burn;    // 0..1; how much fire it is trailing
  float emit;    // emission accumulator, so smoke spawns at a rate not per frame
  int n_mods;
} hf_debris;

typedef struct {
  hf_debris items[HF_DEBRIS_MAX];
  int live;
  uint64_t spawned;
  uint64_t expired;
} hf_debris_pool;

void hf_debris_pool_init(hf_debris_pool *p);
void hf_debris_pool_free(hf_debris_pool *p, SDL_Renderer *ren);

// Cuts the chunk out of the parent's artwork and launches it. `dirx, diry` is
// the impact direction, which adds a push on top of the radial kick.
bool hf_debris_spawn_chunk(hf_debris_pool *p, SDL_Renderer *ren, hf_fx_pool *fx, const hf_ship *parent,
                           const hf_chunk *c, float dirx, float diry, hf_rng *rng);

void hf_debris_tick(hf_debris_pool *p, hf_fx_pool *fx, float dt, hf_rng *rng);

#endif // HF_DEBRIS_H
