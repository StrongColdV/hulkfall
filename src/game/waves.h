// waves.h — the run's timeline, in two levels.
//
// A run is twenty minutes broken in two. The first fifteen are fought against
// people: three warlords on a timer, each one a wall the player has to be
// strong enough to climb. The last five are fought against something that is
// not a ship at all, and nothing the player learned about armour plating
// applies to it.
//
// The break is the point. A single twenty-minute ramp has one shape; two
// levels have two, and the second one can be strange — different enemies,
// different materials, different sounds — without any of it having to make
// sense next to the first.
//
// As before, this is content rather than code: a row is a phase, and tuning
// the game means editing rows.
#ifndef HF_WAVES_H
#define HF_WAVES_H

#include <stdbool.h>

#include "game/ship.h"

// One phase of a level. Times are relative to the start of the level it
// belongs to, which is how the second level can be authored without thinking
// about the first.
typedef struct {
  float at;         // seconds into the level when this phase takes over
  int pop;          // enemies alive at once
  float interval;   // seconds between spawn clusters
  int elite_pct;    // chance an individual spawn is an elite
  int max_size;     // largest hull class allowed to spawn (hf_size_class)
  int boss;         // index into the level's boss list, or -1
  const char *name; // what the HUD calls this stretch of the run
} hf_wave_phase;

// A boss, as the level table sees it: which roster entry, and when.
typedef struct {
  int roster;   // index into HF_BOSSES
  float hp_mul; // multiplier on top of the roster entry
  int escorts;
  // A drawn hull to fly instead of the roster entry's, as "the n-th hull of
  // this size class in the level's artwork". The name stays the roster entry's,
  // because a name is the boss's identity and the hull is what the user drew.
  //
  // -1 keeps the generated hull. Set only where a level's whole point is that
  // its ships are the artwork, which is level one.
  int art_size;  // hf_size_class, or -1
  int art_nth;
} hf_level_boss;

typedef struct {
  const char *name;
  const char *subtitle;
  float duration;   // seconds
  bool organic;     // living ships rather than built ones
  int factions[3];  // which factions spawn here, in weight order
  int n_factions;
  const hf_wave_phase *phases;
  int n_phases;
  const hf_level_boss *bosses;
  int n_bosses;
} hf_level_def;

extern const hf_level_def HF_LEVELS[];
extern const int HF_LEVELS_N;

// Total length of a run, derived from the levels rather than typed twice.
float hf_run_length(void);

// Which level a point in the run falls in, and how far into it. `index` and
// `level_time` may be NULL.
const hf_level_def *hf_level_at(float run_time, int *index, float *level_time);

// The phase in force, given a level and a time within it.
const hf_wave_phase *hf_wave_phase_at(const hf_level_def *lvl, float level_time);

// How much tougher everything is. Difficulty has to grow inside a phase as
// well as between phases, or a level plateaus for minutes at a time.
float hf_wave_power(float run_time);

// Which boss a level's phase refers to, or NULL.
const hf_level_boss *hf_level_boss_at(const hf_level_def *lvl, int index);

// Roster entries.
//
// A boss is now a specific ship rather than a class of ship: `named` indexes
// the hand-authored hull table, so the warlord at five minutes has one
// silhouette, one name and one set of markings, and a player who has met it
// once knows what is coming the next run. The class and the faction come from
// that hull, which is why they are no longer repeated here — the hull class
// ladder (fighter, then frigate, then destroyer) is the hull table's business.
//
// The multipliers stay, because they are the balance: they were measured
// against a hull of the class and are what makes a boss a wall rather than a
// large enemy.
typedef struct {
  int named; // index into HF_NAMED_HULLS
  float hp_mul;
  float shield_mul;
  float damage_mul;
} hf_boss_def;

extern const hf_boss_def HF_BOSSES[];
extern const int HF_BOSSES_N;

// The hull a roster entry flies. NULL for an index that is not a boss.
const hf_named_hull *hf_boss_hull(int roster);
// Name and type line for the HUD, or "-" when there is no such boss.
const char *hf_boss_name(int roster);
const char *hf_boss_class(int roster);

// Where each boss sits in the run, for the tests and for the HUD's "next
// boss" readout.
float hf_boss_time(int level_index, int boss_slot);

#endif // HF_WAVES_H
