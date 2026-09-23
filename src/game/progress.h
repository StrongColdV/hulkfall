// progress.h — salvage, levels, upgrade cards and passive modules.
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

// ── upgrade cards ────────────────────────────────────────────────────────────

typedef enum {
  HF_CARD_WEAPON_NEW = 0, // a weapon the player does not have yet
  HF_CARD_WEAPON_UP,      // another level in one they do
  HF_CARD_PASSIVE,        // a passive module
  // An elemental mod, and the one card that is not an answer in itself: the
  // player asked for upgrades that go on a *specific* weapon of their choosing,
  // so taking this one opens the mount picker and the gun they point at is the
  // gun that gets it. Appended rather than inserted: the kind travels through
  // the snapshot as a number.
  HF_CARD_WEAPON_MOD,
} hf_card_kind;

typedef struct {
  uint8_t kind;
  uint8_t id;    // hf_weapon_id or hf_passive_id
  uint8_t level; // the level it would become
  uint8_t slot;  // weapon slot it would occupy, for a new weapon
} hf_card;

#define HF_CARD_CHOICES 3

// Builds the offered cards. Deterministic in `rng`, so a headless run makes the
// same choices a player would be shown.
void hf_cards_build(hf_card out[HF_CARD_CHOICES], hf_rng *rng, const hf_weapon *weapons, int n_weapons,
                    const uint8_t *passive_levels);

// How far the card's subject can go: eight levels for a weapon, the passive's
// own maximum, three for an elemental mod. One function because the card screen
// draws a row of pips from it and the three screens that show cards each used to
// assume "a weapon".
uint8_t hf_card_max_level(const hf_card *c);


// ── chests ───────────────────────────────────────────────────────────────────
//
// What an elite leaves behind and what a boss always leaves behind. A chest is
// the genre's slot machine: the player cannot influence what is inside, only
// how often they get to open one, and that is exactly why it works.
#define HF_CHEST_MAX 24

typedef struct {
  bool alive;
  float x, y, vx, vy;
  float life;
  float spin;
  uint8_t rolls; // how many items it will give up
} hf_chest;

typedef struct {
  hf_chest items[HF_CHEST_MAX];
  int live;
  int cursor;
  uint64_t dropped;
  uint64_t opened;
} hf_chest_pool;

void hf_chest_pool_init(hf_chest_pool *p);
void hf_chest_pool_clear(hf_chest_pool *p);
void hf_chest_drop(hf_chest_pool *p, hf_rng *rng, float x, float y, int rolls);
// Moves chests and reports the index of one the player just touched, or -1.
int hf_chest_tick(hf_chest_pool *p, float dt, float px, float py, float collect_radius);

// ── what a chest contains ────────────────────────────────────────────────────

#define HF_CHEST_MAX_ITEMS 6

typedef struct {
  hf_card items[HF_CHEST_MAX_ITEMS];
  int n;
  // The jackpot: a weapon that met its evolution recipe in this chest. It is
  // reported separately because it is not one of the rolls — it replaces one.
  bool evolved;
  uint8_t evolved_from;
  uint8_t evolved_to;
  uint8_t evolved_slot;
} hf_chest_loot;

// Rolls the contents. `luck` (0..1) bends both how many items appear and how
// likely the good tiers are; without it the stat would be decoration.
void hf_chest_roll(hf_chest_loot *out, hf_rng *rng, const hf_weapon *weapons, int n_weapons, int* weapon_levels,
                   const uint8_t *passive_levels, int rolls, float luck);

#endif // HF_PROGRESS_H
