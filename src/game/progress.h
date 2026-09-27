// progress.h — salvage, levels and passive modules.
//
// This is the Vampire Survivors engine room. Killing things drops salvage,
// salvage is experience, experience is levels, and levels are a choice between
// three cards. The choice is the only decision in the run besides where to
// fly, so it has to be a real one: every card has to be worth taking sometimes
// and wrong other times.
//
// Salvage is dropped as physical wreckage rather than granted on the kill. That
// is not decoration — it is the reason the destruction model pays for itself
// twice, because the pieces a ship comes apart into are the same pieces the
// player then flies over to collect.
#ifndef HF_PROGRESS_H
#define HF_PROGRESS_H

#include "engine/core.h"
#include "engine/gfx.h"
#include "game/build.h"
#include "game/weapons.h"

// ── salvage ──────────────────────────────────────────────────────────────────

#define HF_LOOT_MAX 512

typedef enum {
  HF_LOOT_SCRAP = 0, // a fighter's remains: small, common
  HF_LOOT_PART,      // a frigate's: worth more
  HF_LOOT_CORE,      // an elite or a capital's: worth a lot
} hf_loot_kind;

typedef struct {
  bool alive;
  float x, y, vx, vy;
  float value;  // experience it carries
  float life;   // seconds before it is lost; <= 0 means it never expires
  float spin;
  uint8_t kind;
} hf_loot;

typedef struct {
  hf_loot items[HF_LOOT_MAX];
  int live;
  int cursor;
  uint64_t dropped;
  uint64_t collected;
} hf_loot_pool;

void hf_loot_pool_init(hf_loot_pool *p);
void hf_loot_pool_clear(hf_loot_pool *p);

// Drops salvage at a point, scattered outward from the wreck it came from.
void hf_loot_drop(hf_loot_pool *p, hf_rng *rng, float x, float y, float total_value, hf_loot_kind kind, int pieces);

// Moves salvage and pulls whatever is inside the pickup radius toward the
// player. Returns the experience collected this tick.
float hf_loot_tick(hf_loot_pool *p, float dt, float px, float py, float pickup_radius, float collect_radius,
                   hf_rng *rng);

// ── passive modules ──────────────────────────────────────────────────────────

typedef struct {
  const char *name;
  const char *short_name;
  const char *desc;
  int rgb[3];
  int max_level;
} hf_passive_def;

extern const hf_passive_def HF_PASSIVES[HF_PAS_COUNT];

// Everything the passives add up to. Recomputed when one is taken, so the
// combat code reads plain numbers instead of walking the passive list.
typedef struct {
  float speed_mul;
  float damage_mul;
  float cooldown_mul;
  float pickup_radius;
  float xp_mul;
  float shield_mul;
  float armor_mul;
  float module_mul;
  float shield_regen_mul;
  float damage_resist; // 0..0.6, applied after armour
  float luck;          // 0..1; scales drop chances and rarity rolls
} hf_stats;

void hf_stats_recompute(hf_stats *st, const uint8_t *passive_levels);

#endif // HF_PROGRESS_H
