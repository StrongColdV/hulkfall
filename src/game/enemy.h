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

// Speed ceiling as a multiple of a hull's thrust rating. Drag settles a ship at
// 0.42 of its rating, so a ceiling at 1.0 never touches normal flight; what it
// stops is a detonation throwing a hull across the field and that hull keeping
// the speed for the rest of the fight. Set lower it also clamped shockwaves and
// knockback, which the tests caught immediately — the point is to bound the
// absurd, not to make ships heavy to push.
// Two, not one: a shockwave is *meant* to throw a hull, and at one the front
// stopped shoving anything heavier than a fighter — measured by the shock test,
// which watched a staged hull fail to move. Two ratings is still a bound: it is
// five times what drag settles a ship at, and nothing in the game produces it
// except an explosion.
#define HF_ENEMY_SPEED_MUL 2.0f
// ...and never below this, because a hull that is not under thrust has a rating
// of zero and a ceiling of zero is a hull that cannot be shoved at all. The
// staged targets in the tests are exactly that, which is how this was found.
#define HF_ENEMY_MIN_KNOCKBACK 150.0f

// How fast a hull's lateral thrusters answer, per second.
//
// This is the number that decides whether an orbiter circles or drifts. It was
// a flat 3.2 for every hull, and that was a regression the player felt: an
// orbiter's steering direction turns with the circle, so a thrust that takes a
// third of a second to answer never reaches full authority at all, and the
// "circling attacker" of the design became something that hung in front of the
// player and slid. Light hulls now answer almost at once and capitals answer
// slowly, which is the mass difference the inertia was for in the first place.
static inline float hf_enemy_strafe_rate(hf_size_class size) {
  switch (size) {
  case HF_SIZE_FIGHTER:
    return 14.0f;
  case HF_SIZE_FRIGATE:
    return 10.0f;
  case HF_SIZE_DESTROYER:
    return 7.0f;
  case HF_SIZE_CRUISER:
    return 4.5f;
  default:
    return 3.2f;
  }
}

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
  float strafe_lag;   // 0..1, how far the lateral thruster has spooled up
  float standoff;     // preferred distance, for the non-ramming behaviours
  float fire_cd;      // seconds until it can shoot again
  // Lit when it fires, falling to zero like a hit flash. An enemy has no
  // weapon slots and no per-weapon state — it shoots from the nose on a
  // cooldown — so one value per hull is the whole of what there is to say.
  float muzzle;
  float fire_rate;    // seconds between shots; <= 0 means it never shoots
  // The guns this hull carries, and which of them fires next.
  //
  // Every enemy used to carry exactly one — one row of the weapon table, drawn
  // at spawn — so a cruiser was a fighter with more hit points: the same round
  // out of the same gun at the same rhythm, and a fleet read as one weapon on
  // many hulls. The set is chosen for the *role* at spawn (a brawler the short
  // guns, a kiter the long ones, a capital three of them) and the index walks it
  // with the mounts, so a three-gun battleship walks its fire along the hull and
  // what comes out of a ship can be read off what the ship is doing.
  uint8_t guns[3];
  uint8_t n_guns;
  uint8_t gun;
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
//
// The class comes first, because the class is the job: a fighter screens, a
// frigate and a destroyer circle, a cruiser closes and unloads, a capital stands
// off and bombards. The faction then moves it by at most one step — TRI never
// stands still, Ludd never circles, a pirate never holds a line.
hf_ai_kind hf_enemy_role_for(hf_faction faction, hf_size_class size);

// How far from the player a role wants to be, in world units, with the faction's
// own character applied. Zero for a seeker, which has no distance in mind.
float hf_enemy_role_standoff(hf_ai_kind role, hf_faction faction);

#endif // HF_ENEMY_H
