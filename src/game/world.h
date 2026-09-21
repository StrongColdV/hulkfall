// world.h — the simulation state.
//
// Everything the game knows lives in one plain struct. Two reasons: a run can
// be hashed byte-for-byte to prove determinism, and a snapshot or a replay is
// someday just a memcpy rather than a serialisation project.
#ifndef HF_WORLD_H
#define HF_WORLD_H

#include "engine/core.h"

// A moving thing in world space. Nose points along -Y at rot == 0, matching
// screen convention so the renderer never has to flip anything.
typedef struct {
  float x, y;
  float vx, vy;
  float rot;      // radians
  float ang_vel;  // radians / second
} hf_body;

// The three-layer durability model the whole game speaks in: shields absorb
// and regenerate, armour is flat mitigation, and the hull is the part that
// actually comes apart into pieces.
typedef struct {
  float shield, shield_max;
  float armor, armor_max;
  float hull, hull_max;
  float flux;   // 0..1, heat-like resource that gates heavy weapons
  int level;
  float xp, xp_next;
} hf_player;

typedef struct {
  uint64_t seed;
  hf_rng rng;
  uint64_t tick;
  float time;
  hf_body ship;
  hf_player player;
  float cam_x, cam_y;
} hf_world;

// Zeroes the whole struct before seeding, padding bytes included, so that
// hashing the bytes of a world is a valid determinism check.
void hf_world_init(hf_world *w, uint64_t seed);

// Advances exactly one fixed tick. Must not read a clock, the filesystem, or
// anything else outside this struct.
void hf_world_tick(hf_world *w);

// FNV-1a over the raw state. Equal hashes after equal seeds mean the
// simulation is reproducible.
uint64_t hf_world_hash(const hf_world *w);

#endif // HF_WORLD_H
