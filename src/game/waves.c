// waves.c — see waves.h.
#include "waves.h"

#include <stddef.h>

#include "game/ship.h"

// ── bosses ───────────────────────────────────────────────────────────────────

const hf_boss_def HF_BOSSES[] = {
    // Each one is a step above the last, and the step is a hull class as well
    // as a multiplier. The multipliers are deliberately modest: the class is
    // already the difficulty, and a destroyer at four times a fighter's size
    // does not also need four times its hit points per module.
    //
    // The names live in the hull table now. The four entries, in order: the
    // pirate war-raft SALT WIDOW, the line cruiser IRON VOW, the cathedral
    // ship THE LONG LITANY, and the brood mother THE BROODFATHER.
    {0, 1.35f, 1.30f, 1.25f},
    {2, 1.75f, 1.55f, 1.35f},
    {7, 2.10f, 1.85f, 1.45f},
    {8, 3.00f, 2.50f, 1.70f},
};
const int HF_BOSSES_N = (int)(sizeof HF_BOSSES / sizeof HF_BOSSES[0]);

const hf_named_hull *hf_boss_hull(int roster) {
  if (roster < 0 || roster >= HF_BOSSES_N) return NULL;
  const int n = HF_BOSSES[roster].named;
  if (n < 0 || n >= HF_NAMED_HULLS_N) return NULL;
  return &HF_NAMED_HULLS[n];
}

const char *hf_boss_name(int roster) {
  const hf_named_hull *h = hf_boss_hull(roster);
  return h ? h->name : "-";
}

const char *hf_boss_class(int roster) {
  const hf_named_hull *h = hf_boss_hull(roster);
  return h ? h->class_line : "-";
}

// ── level one: the scavengers ────────────────────────────────────────────────
//
// Eight minutes of pirates and megacorp outriders. This is the level that
// teaches the game: the hulls are small and scavenged, the waves are readable,
// and the first warlord arrives when the player has had time to assemble
// something.
static const hf_wave_phase L1_PHASES[] = {
    {0.0f, 12, 0.50f, 0, HF_SIZE_FIGHTER, -1, "PATROL"},
    {45.0f, 20, 0.42f, 0, HF_SIZE_FIGHTER, -1, "SKIRMISH"},
    {110.0f, 27, 0.36f, 3, HF_SIZE_FRIGATE, -1, "PRESSURE"},
    {168.0f, 34, 0.32f, 6, HF_SIZE_FRIGATE, -1, "BUILD-UP"},
    {200.0f, 30, 0.38f, 5, HF_SIZE_FRIGATE, 0, "WARLORD"},
    {260.0f, 36, 0.32f, 8, HF_SIZE_FRIGATE, -1, "AFTERMATH"},
    {340.0f, 44, 0.29f, 11, HF_SIZE_DESTROYER, -1, "ESCALATION"},
    {396.0f, 40, 0.34f, 10, HF_SIZE_DESTROYER, 1, "THE BARON"},
    {456.0f, 48, 0.27f, 14, HF_SIZE_DESTROYER, -1, "THE LAST MILE"},
};

// Level one flies the drawn pirate hulls and nothing else, bosses included —
// which is why the second slot no longer fields a Hegemony dreadnought under a
// letter of marque. The drawn set has exactly two capitals, so the two bosses of
// this level are exactly those two ships; the names are kept, because the name
// is the boss's identity and the hull is what the artist drew.
static const hf_level_boss L1_BOSSES[] = {
    {0, 1.15f, 2, HF_SIZE_CAPITAL, 0}, // PIRATE WARLORD
    {1, 1.30f, 3, HF_SIZE_CAPITAL, 1}, // THE BARON
};

// ── level two: the faithful ──────────────────────────────────────────────────
//
// Same species, same materials, same sounds, and a completely different fight,
// because these are disciplined. The waves are tighter, the elites come
// sooner, and the hulls are built rather than scavenged: more towers, more
// decks, more guns facing the same way. A second human level is worth having
// precisely because it is not a second helping — it is the same enemy done
// properly, which is a different thing to fight.
static const hf_wave_phase L2_PHASES[] = {
    {0.0f, 30, 0.34f, 6, HF_SIZE_FRIGATE, -1, "THE LINE"},
    {60.0f, 38, 0.30f, 9, HF_SIZE_FRIGATE, -1, "CLOSE ORDER"},
    {140.0f, 44, 0.27f, 12, HF_SIZE_DESTROYER, -1, "THE FLEET"},
    {230.0f, 40, 0.33f, 11, HF_SIZE_DESTROYER, 0, "CATHEDRAL SHIP"},
    {300.0f, 50, 0.26f, 15, HF_SIZE_DESTROYER, -1, "AFTERMATH"},
    {390.0f, 56, 0.23f, 18, HF_SIZE_CRUISER, -1, "THE HAMMER"},
    {450.0f, 52, 0.30f, 16, HF_SIZE_CRUISER, 1, "GRAND CRUSADE"},
};

static const hf_level_boss L2_BOSSES[] = {
    {2, 1.55f, 3, -1, 0}, // LUDD CATHEDRAL
    {1, 1.95f, 4, -1, 0}, // HEGEMONY DREADNOUGHT
};

// ── level three: what grew in the dark ───────────────────────────────────────
//
// Six minutes of something that is not a ship. Nothing the player learned
// about armour applies: the modules are the same and the material is not, hits
// throw blood instead of sparks, and whatever is at the end of it is not
// commanded by anyone.
static const hf_wave_phase L3_PHASES[] = {
    {0.0f, 26, 0.32f, 8, HF_SIZE_FRIGATE, -1, "BREACH"},
    {50.0f, 34, 0.28f, 12, HF_SIZE_DESTROYER, -1, "THE NEST"},
    {120.0f, 42, 0.24f, 16, HF_SIZE_DESTROYER, -1, "THE SWARM"},
    {190.0f, 48, 0.21f, 20, HF_SIZE_CRUISER, -1, "HIVE"},
    {250.0f, 44, 0.28f, 18, HF_SIZE_CRUISER, 0, "BROODFATHER"},
    {320.0f, 40, 0.26f, 16, HF_SIZE_CRUISER, -1, "COLLAPSE"},
};

static const hf_level_boss L3_BOSSES[] = {
    {3, 1.0f, 4, -1, 0}, // THE BROODFATHER
};

// ── the tables ───────────────────────────────────────────────────────────────

#define HF_NELEMS(a) (int)(sizeof(a) / sizeof((a)[0]))

const hf_level_def HF_LEVELS[] = {
    // One faction, and it is the only level that is one faction. The megacorp
    // outriders that used to share this level were the reason a third of it was
    // not the artwork: the level is called THE SCAVENGERS and it is the drawn
    // pirate hulls or it is nothing.
    {"LEVEL 1", "THE SCAVENGERS", 460.0f, false, {HF_FACTION_PIRATE}, 1, L1_PHASES, HF_NELEMS(L1_PHASES),
     L1_BOSSES, HF_NELEMS(L1_BOSSES)},
    {"LEVEL 2", "THE FAITHFUL", 512.0f, false, {HF_FACTION_HEGEMONY, HF_FACTION_LUDD}, 2, L2_PHASES,
     HF_NELEMS(L2_PHASES), L2_BOSSES, HF_NELEMS(L2_BOSSES)},
    {"LEVEL 3", "WHAT GREW IN THE DARK", 380.0f, true, {HF_FACTION_SWARM}, 1, L3_PHASES, HF_NELEMS(L3_PHASES),
     L3_BOSSES, HF_NELEMS(L3_BOSSES)},
};

const int HF_LEVELS_N = HF_NELEMS(HF_LEVELS);

float hf_run_length(void) {
  float total = 0.0f;
  for (int i = 0; i < HF_LEVELS_N; i++) total += HF_LEVELS[i].duration;
  return total;
}

const hf_level_def *hf_level_at(float run_time, int *index, float *level_time) {
  float acc = 0.0f;
  for (int i = 0; i < HF_LEVELS_N; i++) {
    const float end = acc + HF_LEVELS[i].duration;
    // The last level claims everything past its end, so a run that overshoots
    // by a frame does not fall off the table.
    if (run_time < end || i == HF_LEVELS_N - 1) {
      if (index) *index = i;
      if (level_time) *level_time = run_time - acc;
      return &HF_LEVELS[i];
    }
    acc = end;
  }
  if (index) *index = HF_LEVELS_N - 1;
  if (level_time) *level_time = run_time;
  return &HF_LEVELS[HF_LEVELS_N - 1];
}

const hf_wave_phase *hf_wave_phase_at(const hf_level_def *lvl, float level_time) {
  if (!lvl || lvl->n_phases <= 0) return NULL;
  const hf_wave_phase *cur = &lvl->phases[0];
  for (int i = 0; i < lvl->n_phases; i++) {
    if (level_time >= lvl->phases[i].at) cur = &lvl->phases[i];
    else break;
  }
  return cur;
}

float hf_wave_power(float run_time) {
  // Linear in minutes and slow: doubling is a twenty-minute affair. The rest of
  // the ramp is meant to come from population and from the player's own
  // upgrades, which is the bargain the genre runs on.
  const float minutes = run_time / 60.0f;
  return 1.0f + minutes * 0.085f;
}

const hf_level_boss *hf_level_boss_at(const hf_level_def *lvl, int index) {
  if (!lvl || index < 0 || index >= lvl->n_bosses) return NULL;
  return &lvl->bosses[index];
}

float hf_boss_time(int level_index, int boss_slot) {
  if (level_index < 0 || level_index >= HF_LEVELS_N) return -1.0f;
  const hf_level_def *lvl = &HF_LEVELS[level_index];
  if (boss_slot < 0 || boss_slot >= lvl->n_bosses) return -1.0f;

  float base = 0.0f;
  for (int i = 0; i < level_index; i++) base += HF_LEVELS[i].duration;

  for (int i = 0; i < lvl->n_phases; i++) {
    if (lvl->phases[i].boss == boss_slot) return base + lvl->phases[i].at;
  }
  return -1.0f;
}
