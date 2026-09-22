// enemy.h — the things that come at you.
//
// Milestone 3 needs targets, so this is the minimum that makes the guns worth
// watching: a pool of hostile hulls that fly at the player and shoot back.
// Milestone 4 grows it into factions, elites and bosses; the shape here is
// chosen so that growth is additive rather than a rewrite.
#ifndef HF_ENEMY_H
#define HF_ENEMY_H

#include "engine/core.h"
#include "game/damage.h"
#include "game/projectile.h"

#define HF_ENEMY_MAX 512

typedef enum {
  HF_AI_SEEK = 0, // straight at the player, contact damage
  HF_AI_KITE,     // holds a long standoff and snipes
  HF_AI_ORBIT,    // circles fast, hard to hit, fires often
  HF_AI_BRAWL,    // closes to medium range and holds there, pounding away
  HF_AI_COUNT
} hf_ai_kind;

// What tier of threat this is. Elites are ordinary hulls made dangerous; a
// boss is an event with its own health bar.
typedef enum {
  HF_TIER_NORMAL = 0,
  HF_TIER_ELITE,
  HF_TIER_BOSS,
} hf_tier;

typedef struct {
  bool alive;
  hf_ship ship;
  uint8_t design_idx;
  uint8_t ai;
  float speed;        // world units per second
  float turn_rate;    // radians per second
  float standoff;     // preferred distance, for the non-ramming behaviours
  float fire_cd;      // seconds until it can shoot again
  // Lit when it fires, falling to zero like a hit flash. An enemy has no
  // weapon slots and no per-weapon state — it shoots from the nose on a
  // cooldown — so one value per hull is the whole of what there is to say.
  float muzzle;
  float fire_rate;    // seconds between shots; <= 0 means it never shoots
  // Which row of HF_WEAPONS this hull is carrying, and which of its own mounts
  // fired last.
  //
  // Every enemy in the game used to fire the same round — one colour, one
  // speed, one size — from a single point at the nose, so a pirate fighter and
  // a Hegemony cruiser were the same gun on different hulls. The table was
  // already there and the player was already using it; what was missing on the
  // enemy side was any reason to look at it.
  uint8_t weapon;     // hf_weapon_id
  uint8_t mount;      // cycles through the hull's living weapon modules
  // How much of the round's flight time this gunner accounts for when aiming.
  //
  // 0 aims at where the player is, which is where they no longer are by the
  // time the round arrives; 1 aims at where they will be. It is the cheapest
  // characterisation in the game — Ludd spray and pray, the Hegemony calculate —
  // and it is what makes movement a decision rather than an off switch.
  float lead;
  float shot_damage;
  // How fast this hull's rounds travel, in world units per second.
  //
  // The player's guns fire at the weapon table's own speeds and an enemy used
  // to as well, which made incoming fire a thing that arrived rather than a
  // thing that came at you: a round from off the screen crosses the gap in
  // under a second and there is nothing to do about it. Enemy fire is slow on
  // purpose — slow enough to see, to read the direction of, and to fly out of —
  // and it varies from ship to ship, so a wing does not arrive as one wall.
  float shot_speed;
  float contact_dps;  // damage per second while touching the player
  float contact_cd;   // seconds until it can ram again
  float xp;           // salvage it will be worth
  float spawn_anim;   // 1 when it appears, decays to 0
  uint8_t tier;       // hf_tier
  uint8_t boss_index; // which entry of HF_BOSSES, when tier is boss
  float max_hull;     // module count at spawn, for the boss health bar
} hf_enemy;

typedef struct {
  hf_enemy items[HF_ENEMY_MAX];
  int live;
  uint64_t spawned;
  uint64_t killed;
} hf_enemy_pool;

void hf_enemy_pool_init(hf_enemy_pool *p);

// Claims a free slot, or recycles the one furthest from the player when the
// pool is full — the enemy the player is least likely to notice leaving.
hf_enemy *hf_enemy_claim(hf_enemy_pool *p, float px, float py);

// Steers, thrusts, and shoots. `player` may be NULL, in which case the enemy
// just drifts.
void hf_enemy_tick(hf_enemy *e, float dt, const hf_ship *player, hf_proj_pool *shots, hf_rng *rng);

// Pushes hulls out of each other. Called once a tick, before anything moves.
//
// Nothing else in this file knows that an enemy has neighbours: every steering
// formula is a function of where the player is, so a wing of them flies the same
// curve at the same phase and ends up stacked. On screen that is not a wing, it
// is one smear of plating, and it looks exactly like a renderer bug.
void hf_enemy_separate(hf_enemy_pool *p, float dt);

// What a given faction fields at a given size. A role is something a fleet
// does rather than something a faction is, so this is a function of both: the
// same fleet sends a screen, a line, and guns that fire over it.
hf_ai_kind hf_enemy_role_for(hf_faction faction, hf_size_class size);

#endif // HF_ENEMY_H
