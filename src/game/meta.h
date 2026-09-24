// meta.h — what survives a run.
//
// A roguelite needs a reason to start again after losing, and the reason has
// to be something the last run left behind. Here that is salvage: the same
// material the wrecks shed inside a run is banked when the run ends, and spent
// on the carrier that launches the next one.
//
// The rules that keep it honest:
//
//   * Nothing here can make a bad pilot good. Every track is a modest
//     percentage, capped, and the caps are asserted by the self-tests.
//   * Nothing here is random. A run records what it earned, and the record is
//     written to disk with a checksum so a corrupt file is detected rather than
//     silently read as a pile of free upgrades.
//   * A run that is deliberately started fresh — as every balance measurement
//     is — ignores all of it, so a measurement is about the game and not about
//     how long the machine has been playing.
#ifndef HF_META_H
#define HF_META_H

#include <stdbool.h>
#include <stdint.h>

#include "game/ship.h"
#include "game/weapons.h"

// ── permanent upgrade tracks ─────────────────────────────────────────────────

typedef enum {
  HF_META_HULL = 0,   // more hit points in every module
  HF_META_SHIELD,     // stronger shields
  HF_META_DAMAGE,     // more weapon damage
  HF_META_SPEED,      // a faster hull
  HF_META_SALVAGE,    // more experience from the same wreck
  HF_META_HEADSTART,  // begin the run with levels already banked
  HF_META_TRACK_COUNT
} hf_meta_track;

typedef struct {
  const char *name;
  const char *desc;
  int max_level;
  uint32_t cost_base; // scrap for the first rank; each rank costs more
  float per_level;    // what one rank is worth
} hf_meta_def;

extern const hf_meta_def HF_META_TRACKS[HF_META_TRACK_COUNT];

uint32_t hf_meta_track_cost(hf_meta_track t, int current_level);

// ── starting hulls ───────────────────────────────────────────────────────────

typedef struct {
  const char *name;
  const char *desc;
  hf_faction faction;
  hf_size_class size;
  hf_weapon_id start[3];
  int n_start;
  uint32_t unlock_cost; // 0 for the hull the player begins with
  // The drawn hull this ship flies, by the name in the art registry, or NULL to
  // have one generated. A drawing is what the editor makes and what the game has
  // been able to load since the section map landed; the player flying one is the
  // last step of that.
  const char *hull;
} hf_player_ship;

extern const hf_player_ship HF_PLAYER_SHIPS[];
extern const int HF_PLAYER_SHIPS_N;

// The hull a run flies when the roster has nothing to offer.
//
// The roster is the player's own ships, and it is deliberately empty right now:
// the hull that will fill it is being drawn, and every placeholder that was in
// it has been removed rather than left to be mistaken for a decision. An empty
// table cannot be indexed, so every reader goes through this instead of through
// `HF_PLAYER_SHIPS[ship_index]`, and a run with no roster flies one generated
// hull with a working kit.
//
// This is what keeps the game playable while the drawing is being made. It is
// *not* a ship: nothing in the hangar offers it, its name says what it is, and
// the moment HF_PLAYER_SHIPS has an entry this is unused.
const hf_player_ship *hf_player_ship_at(int index);

// ── the record ───────────────────────────────────────────────────────────────

#define HF_META_MAGIC 0x48464d31u // "HFM1"

typedef struct {
  uint32_t magic;
  uint32_t version;
  uint64_t scrap;
  uint8_t tracks[HF_META_TRACK_COUNT];
  uint32_t ships_unlocked; // bitmask over HF_PLAYER_SHIPS
  uint32_t runs, wins;
  uint32_t best_kills;
  uint32_t best_time_s;
  uint32_t selected_ship;
  uint32_t checksum;
} hf_meta;

// Zeroed and sane: one hull unlocked, nothing bought.
void hf_meta_reset(hf_meta *m);

// True when the bytes look like a save this build understands. A file that
// fails this is treated as absent rather than as free progress.
bool hf_meta_valid(const hf_meta *m);

// Where the record lives. Honours HF_META_PATH so a test can point somewhere
// harmless instead of overwriting a real player's progress.
const char *hf_meta_path(char *buf, size_t cap);

bool hf_meta_load(hf_meta *m);
bool hf_meta_save(const hf_meta *m);

// ── between runs ─────────────────────────────────────────────────────────────

// What a finished run earned. Losing still pays: a run that ends early has to
// leave something behind or there is no reason to have played it.
uint64_t hf_meta_award(uint64_t kills, int level, float survived_s, bool won);

// Records the outcome and banks the scrap.
void hf_meta_record_run(hf_meta *m, uint64_t kills, int level, float survived_s, bool won);

bool hf_meta_ship_unlocked(const hf_meta *m, int ship_index);
bool hf_meta_buy_ship(hf_meta *m, int ship_index);
bool hf_meta_buy_track(hf_meta *m, hf_meta_track t);

// The multipliers a run starts with, derived from the tracks.
typedef struct {
  float module_mul;
  float shield_mul;
  float armor_mul;
  float damage_mul;
  float speed_mul;
  float xp_mul;
  int headstart_levels;
} hf_meta_bonus;

void hf_meta_bonus_of(const hf_meta *m, hf_meta_bonus *out);

#endif // HF_META_H
