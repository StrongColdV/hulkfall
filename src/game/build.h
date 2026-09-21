// build.h — the vocabulary a build is described in.
//
// Rarity and passive identity are shared between the weapon table (which names
// the passive a weapon evolves with) and the progression system (which owns
// what a passive does). Keeping them in either one makes a cycle, so they live
// here: the words, without the machinery.
#ifndef HF_BUILD_H
#define HF_BUILD_H

#include <SDL3/SDL.h>

// ── rarity ───────────────────────────────────────────────────────────────────
//
// The tier is what the player is really gambling on: which weapon a chest
// holds matters less than whether the chest was kind. The colours are the
// whole interface — a player learns them in one run and can then read a drop
// from across the screen.
typedef enum {
  HF_RARITY_COMMON = 0,
  HF_RARITY_UNCOMMON,
  HF_RARITY_RARE,
  HF_RARITY_LEGENDARY,
  HF_RARITY_COUNT
} hf_rarity;

const char *hf_rarity_name(hf_rarity r);
SDL_FColor hf_rarity_color(hf_rarity r);
// Relative weight of rolling this tier, before luck is applied.
float hf_rarity_weight(hf_rarity r);

// ── passive modules ──────────────────────────────────────────────────────────

typedef enum {
  HF_PAS_BULKHEAD = 0, // more hit points in every module
  HF_PAS_THRUSTERS,    // more speed
  HF_PAS_FLUX,         // faster weapons
  HF_PAS_TARGETING,    // more damage
  HF_PAS_GANTRY,       // wider pickup radius and more experience
  HF_PAS_SHIELD,       // stronger, faster-regenerating shields
  HF_PAS_ARMOR,        // more armour
  HF_PAS_HARDENED,     // flat damage reduction
  HF_PAS_LUCK,         // better drops, and better rolls when they come
  HF_PAS_COUNT
} hf_passive_id;

#endif // HF_BUILD_H
