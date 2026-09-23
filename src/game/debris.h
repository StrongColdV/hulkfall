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

// How much of the parent's velocity a piece takes with it when it comes loose.
//
// Not all of it, and this is the second half of "остовы врагов слишком быстро
// летают": a section inherits its parent's motion at the instant of the break,
// and an enemy under thrust is doing two hundred units a second by then, so a
// kill left its pieces travelling at the speed of the ship that died and holding
// it. A third is enough that a piece still goes the way its ship was going — the
// direction is the part that reads as momentum — without the wreckage outrunning
// the fight it came from.
#define HF_DEBRIS_INHERIT 0.35f

// The fastest a piece of wreckage is ever thrown, in world units per second.
//
// A cap and not a scale: an explosion still throws a piece further than a shell
// does, because the push below the cap is untouched. What it stops is the tail —
// a capital going up next to a heap of plating used to send one plank across the
// screen at nine hundred units a second. See apply_push in debris.c.
#define HF_DEBRIS_MAX_SPEED 420.0f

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

// The same, for a section big enough to be half a ship.
//
// "Не странно, когда на тебя летит половина корабля?" — no, it is strange, and
// this is the answer. A limb that loses its path to the core comes off as one
// connected component, and for a frigate broken in two that component is half
// the hull: one rigid body, half the artwork of a warship, flying at the player
// with the parent's momentum. Nothing about it reads as wreckage — it reads as a
// ship that has decided to ram.
//
// So a large section is cut into parts before it becomes a body. Physically that
// is what a hull does: the frames give way at different places along the break,
// and a ship that loses its spine comes away in slabs rather than in one piece.
// Mechanically each part is its own chunk — its own module list, its own
// centroid, its own box — cut from the same artwork by the same torn-edge rule,
// so the break *between* the parts is ragged like every other break in the game.
//
// Returns how many bodies were launched, 0 if none could be.
// Up to ten, because half a capital's flank is forty-odd modules and four
// pieces of ten is not the answer to "half a ship is flying at me" — but a cap
// all the same, because the pool, the sprite table and the frame all have
// limits and a section that shattered into sixty pieces would find them.
#define HF_SECTION_PARTS 10      // the most pieces one section comes apart into
#define HF_SECTION_MAX_MODS 4    // and the most modules one body may carry
int hf_debris_spawn_section(hf_debris_pool *p, SDL_Renderer *ren, hf_fx_pool *fx, const hf_ship *parent,
                            const hf_chunk *c, float dirx, float diry, hf_rng *rng);

// Splits a chunk into at most `max_out` parts along its longer grid axis, each
// carrying at most HF_SECTION_MAX_MODS modules, and returns how many it wrote.
// A chunk that is already small comes back as one part, unchanged. Exposed so a
// test can assert the sizes rather than the picture.
int hf_debris_split_section(const hf_ship_design *d, const hf_chunk *c, hf_chunk *out, int max_out);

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
