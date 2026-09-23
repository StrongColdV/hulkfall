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

// Whether a sprite pixel belongs to a detached piece.
//
// The piece's own modules, minus a deterministic scatter along its boundary,
// plus a thinner fringe of the neighbours it tore away with it. Exposed because
// the shape of a torn section is the one thing about it a test can measure:
// "sections should follow the hull's geometry, not be square".
bool hf_debris_chunk_keeps_pixel(const hf_ship_design *d, const uint8_t *in_chunk, int px, int py);

// How far a sprite pixel is from that piece, in pixels, up to `max`: zero for
// the piece's own pixels, `max + 1` for anything further away than that.
int hf_debris_chunk_distance(const hf_ship_design *d, const uint8_t *in_chunk, int px, int py, int max);

// Cuts the chunk out of the parent's artwork and launches it. `dirx, diry` is
// the impact direction, which adds a push on top of the radial kick.
bool hf_debris_spawn_chunk(hf_debris_pool *p, SDL_Renderer *ren, hf_fx_pool *fx, const hf_ship *parent,
                           const hf_chunk *c, float dirx, float diry, hf_rng *rng);

// Throws the modules a hit knocked off a hull that is still a hull.
//
// A section that comes loose is a chunk and leaves as one body. A module that
// dies where it stands used to leave nothing behind but a hole, so a ship under
// sustained fire was erased plate by plate with nothing to show for it: this is
// the plate itself, tumbling away, cut from the artwork of the ship it came off.
//
// `budget` caps how many bodies one hit may make. A module smaller than
// HF_FLAKE_MIN_PX across is not worth a texture — it becomes sparks and smoke
// in the caller instead — and the whole set is cut from a single readback of
// the sprite, because the readback is the expensive half.
#define HF_FLAKE_MIN_PX 4
int hf_debris_spawn_flakes(hf_debris_pool *p, SDL_Renderer *ren, hf_fx_pool *fx, const hf_ship *parent,
                           const hf_flake *flakes, int n, float dirx, float diry, int budget, hf_rng *rng);

void hf_debris_tick(hf_debris_pool *p, hf_fx_pool *fx, float dt, hf_rng *rng);

// ── the physics that makes a wreck a wreck ───────────────────────────────────
//
// Wreckage is the only thing in the game made of rigid bodies, and until this
// existed it behaved like none of them. A piece inherited its parent's velocity,
// took a small random kick and a random spin, and then drifted for fifteen
// seconds — measured, a hundred-and-five-module capital's wreck crawled at
// thirty-six units a second and spread forty-two units in two, which is a
// hundred-and-eighty-unit hull coming apart into a clump that stays a clump.
//
// Three things were missing, and all three are the same thing: nothing ever
// pushed a piece except the moment it was born.
//
//   * a blast front pushes it as the front goes past,
//   * a blast at a point throws it once, when it goes off,
//   * and pieces push each other, so a wreck behaves like a heap of solid
//     objects rather than a set of ghosts that share a silhouette.

// The front of a shockwave crossing the field. Bodies between `lo` and `hi` from
// the centre are the ones it passed over this tick, which is what makes a front
// strike each piece exactly once instead of shoving everything inside the
// circle on every tick.
void hf_debris_shock(hf_debris_pool *p, float x, float y, float lo, float hi, float push, float max_radius);

// A blast at a point — a magazine, a reactor — which is an instant rather than
// a front, so every body inside the radius takes it once.
void hf_debris_blast(hf_debris_pool *p, float x, float y, float radius, float push);

// Keeps the bodies out of each other. Cheap enough to run every tick because
// the pool is small and the test is a circle.
void hf_debris_collide(hf_debris_pool *p, float dt);

#endif // HF_DEBRIS_H
