// meta.c — see meta.h.
#include "meta.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ── tracks ───────────────────────────────────────────────────────────────────

// Deliberately modest. A permanent upgrade that doubles a stat turns every
// later run into a formality, and the point of the genre is that the runs stay
// runs. Five ranks of anything here is worth well under half again.
const hf_meta_def HF_META_TRACKS[HF_META_TRACK_COUNT] = {
    [HF_META_HULL] = {"CARRIER BULKHEADS", "every module starts tougher", 5, 120, 0.05f},
    [HF_META_SHIELD] = {"CARRIER SHIELDING", "shields start stronger", 5, 120, 0.08f},
    [HF_META_DAMAGE] = {"CARRIER GUNNERY", "weapons hit harder", 5, 180, 0.05f},
    [HF_META_SPEED] = {"CARRIER ENGINES", "the hull moves faster", 5, 140, 0.04f},
    [HF_META_SALVAGE] = {"CARRIER GANTRY", "more experience per wreck", 5, 160, 0.06f},
    [HF_META_HEADSTART] = {"VETERAN CREW", "begin the run with levels banked", 3, 320, 1.0f},
};

uint32_t hf_meta_track_cost(hf_meta_track t, int current_level) {
  if (t < 0 || t >= HF_META_TRACK_COUNT) return 0;
  const hf_meta_def *d = &HF_META_TRACKS[t];
  if (current_level >= d->max_level) return 0;
  // Fifty percent more per rank, so the last rank of a track costs about five
  // times the first and the choice of which to finish is a real one.
  uint32_t cost = d->cost_base;
  for (int i = 0; i < current_level; i++) cost = cost + cost / 2;
  return cost;
}

// ── starting hulls ───────────────────────────────────────────────────────────

// Four hulls, each a different opening hand rather than a strictly better one.
// The scout is fast and starts with the two easiest weapons; the lancer trades
// toughness for a railgun; the bulwark is slow and hard to kill; the nexus
// begins with the strangest weapons in the game.
// The roster of hulls the player can fly.
//
// One entry, and it is the hull the player drew: Filia, off the technical sheet
// in docs/handover-filia.md. The five generated starters and the drawn
// K-03_BROADSIDE cruiser that used to be here are gone — the sheet is explicit
// that this hull has exactly three mounts and nothing else may be bolted to her,
// and a hangar offering four ships nothing supports is a hangar full of lies.
//
// Her opening hand is the three mounts the sheet describes: the twin autocannon
// in the barbette (the drawing's two barrels, one trigger), and the port and
// starboard aft nests, which are autocannons because a mount is only as good as
// the gun in it and those two have to be able to answer a fighter. The order is
// the hull's own mount order — turret, then port, then starboard — so the fit
// and the drawing agree about which gun is which.
//
// The table is read through hf_player_ship_at() everywhere, so a roster that
// somehow ends up empty is a supported state rather than a crash: a run still
// flies, in the fallback hull defined below.
const hf_player_ship HF_PLAYER_SHIPS[] = {
    {"FILIA", "citadel battleship: a twin turret and two aft nests, drawn by hand", HF_FACTION_HEGEMONY,
     HF_SIZE_CAPITAL, {HF_WPN_AUTOCANNON, HF_WPN_MG, HF_WPN_MG}, 3, 0, "FILIA"},
};

// The hull a run flies when the roster has nothing to offer.
//
// Generated, not drawn, and it says so in its own name — a placeholder that
// looks like a decision is how a placeholder survives into a release. It is a
// Hegemony frigate with the kit that measured best for a hull nobody has chosen
// yet: a round that bites, a mount that fires often, and something that reaches.
//
// Nothing reaches it through the hangar: it answers only for an index the roster
// does not have, which is what keeps "every reader goes through
// hf_player_ship_at" honest.
static const hf_player_ship FALLBACK_SHIP = {
    "RESERVE CUTTER", "a stand-in hull while the roster is empty", HF_FACTION_HEGEMONY, HF_SIZE_FRIGATE,
    {HF_WPN_AUTOCANNON, HF_WPN_RAILGUN, HF_WPN_MISSILES}, 3, 0, NULL,
};

const hf_player_ship *hf_player_ship_at(int index) {
  if (index >= 0 && index < HF_PLAYER_SHIPS_N) return &HF_PLAYER_SHIPS[index];
  return &FALLBACK_SHIP;
}

const int HF_PLAYER_SHIPS_N = (int)(sizeof HF_PLAYER_SHIPS / sizeof HF_PLAYER_SHIPS[0]);

// ── the record ───────────────────────────────────────────────────────────────

// FNV-1a over everything but the checksum field itself.
//
// The length is offsetof, not sizeof minus four. The struct ends with a
// four-byte field and then, because of the eight-byte alignment its uint64_t
// demands, four more bytes of trailing padding — so "everything except the
// last four bytes" included the checksum in its own input and the record could
// never validate against itself.
static uint32_t meta_checksum(const hf_meta *m) {
  const uint8_t *p = (const uint8_t *)m;
  const size_t n = offsetof(hf_meta, checksum);
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) {
    h ^= p[i];
    h *= 16777619u;
  }
  return h ? h : 1u;
}

void hf_meta_reset(hf_meta *m) {
  memset(m, 0, sizeof *m);
  m->magic = HF_META_MAGIC;
  m->version = 1;
  m->ships_unlocked = 1u; // the hull a run starts in is always available
  m->selected_ship = 0;
  m->checksum = meta_checksum(m);
}

bool hf_meta_valid(const hf_meta *m) {
  if (!m) return false;
  if (m->magic != HF_META_MAGIC) return false;
  if (m->version != 1) return false;
  // What the record has to guarantee is that it is a record: a known magic, a
  // version this build understands, tracks inside their limits, and a checksum
  // that matches its own contents.
  //
  // Which hull it says was chosen is deliberately *not* part of that. The roster
  // changes — it held five hulls, then none while Filia was being drawn, and now
  // holds her — and a record that names a hull this build does not have is still
  // a true record of what the player earned. Refusing it would delete their
  // salvage to punish them for a ship that no longer exists; hf_meta_load repairs
  // the selection instead. That is not hypothetical: it is the save that was on
  // this machine when Filia landed, which chose hull 1 of a roster of one.
  for (int i = 0; i < HF_META_TRACK_COUNT; i++) {
    if (m->tracks[i] > HF_META_TRACKS[i].max_level) return false;
  }
  return m->checksum == meta_checksum(m);
}

const char *hf_meta_path(char *buf, size_t cap) {
  // An explicit override first: tests must be able to run without touching a
  // real player's progress, and a wrong test that overwrites a save file is
  // the kind of bug nobody forgives.
  const char *override = getenv("HF_META_PATH");
  if (override && override[0]) {
    snprintf(buf, cap, "%s", override);
    return buf;
  }
  const char *xdg = getenv("XDG_DATA_HOME");
  if (xdg && xdg[0]) {
    snprintf(buf, cap, "%s/hulkfall/progress.dat", xdg);
    return buf;
  }
  const char *home = getenv("HOME");
  snprintf(buf, cap, "%s/.local/share/hulkfall/progress.dat", home ? home : ".");
  return buf;
}

bool hf_meta_load(hf_meta *m) {
  hf_meta_reset(m);
  char path[512];
  hf_meta_path(path, sizeof path);

  FILE *f = fopen(path, "rb");
  if (!f) return false; // no save yet is not an error

  hf_meta tmp;
  const size_t got = fread(&tmp, 1, sizeof tmp, f);
  fclose(f);
  if (got != sizeof tmp) return false;
  // A file that fails validation is treated as absent. Reading it anyway would
  // mean a corrupt save silently granting whatever the bytes happened to say.
  if (!hf_meta_valid(&tmp)) return false;

  // The hull it names, repaired rather than refused: a record written before the
  // roster changed names a hull this build may not have, and the only part of it
  // that is wrong is which ship is selected. Everything the player earned is
  // kept, and the run starts in the first hull there is. The next write records
  // the repair, so this happens once per roster change and never again.
  if (tmp.selected_ship >= (uint32_t)HF_PLAYER_SHIPS_N) tmp.selected_ship = 0;

  *m = tmp;
  return true;
}

bool hf_meta_save(const hf_meta *m) {
  char path[512];
  hf_meta_path(path, sizeof path);

  // Make sure the directory exists: a first run has nowhere to write.
  char dir[512];
  snprintf(dir, sizeof dir, "%s", path);
  char *slash = strrchr(dir, '/');
  if (slash) {
    *slash = '\0';
    char cmd[600];
    // A single mkdir -p through the shell is the shortest correct thing here;
    // the path is ours and contains no user input.
    snprintf(cmd, sizeof cmd, "mkdir -p '%s' 2>/dev/null", dir);
    if (system(cmd) != 0) {
      // Not fatal on its own: the fopen below reports the real problem.
    }
  }

  hf_meta tmp = *m;
  tmp.checksum = meta_checksum(&tmp);

  FILE *f = fopen(path, "wb");
  if (!f) return false;
  const size_t put = fwrite(&tmp, 1, sizeof tmp, f);
  const bool ok = (put == sizeof tmp) && (fclose(f) == 0);
  if (!ok) remove(path);
  return ok;
}

// ── between runs ─────────────────────────────────────────────────────────────

uint64_t hf_meta_award(uint64_t kills, int level, float survived_s, bool won) {
  // Three ingredients, because rewarding only one of them teaches only one
  // thing: kills reward fighting, time rewards surviving, levels reward doing
  // both well enough to grow.
  uint64_t scrap = kills * 2u;
  scrap += (uint64_t)(survived_s / 10.0f);
  scrap += (uint64_t)level * 6u;
  if (won) scrap = scrap * 3u + 500u;
  // A floor, so even a disastrous run pays something and the first upgrade is
  // always within reach of a few attempts.
  if (scrap < 25u) scrap = 25u;
  return scrap;
}

void hf_meta_record_run(hf_meta *m, uint64_t kills, int level, float survived_s, bool won) {
  m->scrap += hf_meta_award(kills, level, survived_s, won);
  m->runs++;
  if (won) m->wins++;
  if (kills > m->best_kills) m->best_kills = (uint32_t)kills;
  if ((uint32_t)survived_s > m->best_time_s) m->best_time_s = (uint32_t)survived_s;
}

bool hf_meta_ship_unlocked(const hf_meta *m, int ship_index) {
  if (ship_index < 0 || ship_index >= HF_PLAYER_SHIPS_N) return false;
  if (hf_player_ship_at(ship_index)->unlock_cost == 0) return true;
  return (m->ships_unlocked & (1u << ship_index)) != 0;
}

bool hf_meta_buy_ship(hf_meta *m, int ship_index) {
  if (ship_index < 0 || ship_index >= HF_PLAYER_SHIPS_N) return false;
  if (hf_meta_ship_unlocked(m, ship_index)) return false;
  const uint32_t cost = hf_player_ship_at(ship_index)->unlock_cost;
  if (m->scrap < cost) return false;
  m->scrap -= cost;
  m->ships_unlocked |= (1u << ship_index);
  return true;
}

bool hf_meta_buy_track(hf_meta *m, hf_meta_track t) {
  if (t < 0 || t >= HF_META_TRACK_COUNT) return false;
  const int lvl = m->tracks[t];
  if (lvl >= HF_META_TRACKS[t].max_level) return false;
  const uint32_t cost = hf_meta_track_cost(t, lvl);
  if (m->scrap < cost) return false;
  m->scrap -= cost;
  m->tracks[t]++;
  return true;
}

void hf_meta_bonus_of(const hf_meta *m, hf_meta_bonus *out) {
  memset(out, 0, sizeof *out);
  out->module_mul = 1.0f;
  out->shield_mul = 1.0f;
  out->armor_mul = 1.0f;
  out->damage_mul = 1.0f;
  out->speed_mul = 1.0f;
  out->xp_mul = 1.0f;
  if (!m) return;

  out->module_mul += HF_META_TRACKS[HF_META_HULL].per_level * (float)m->tracks[HF_META_HULL];
  out->shield_mul += HF_META_TRACKS[HF_META_SHIELD].per_level * (float)m->tracks[HF_META_SHIELD];
  // Armour rides on the same track as shields: a carrier refit that hardened
  // one and not the other would just move the problem.
  out->armor_mul = out->shield_mul;
  out->damage_mul += HF_META_TRACKS[HF_META_DAMAGE].per_level * (float)m->tracks[HF_META_DAMAGE];
  out->speed_mul += HF_META_TRACKS[HF_META_SPEED].per_level * (float)m->tracks[HF_META_SPEED];
  out->xp_mul += HF_META_TRACKS[HF_META_SALVAGE].per_level * (float)m->tracks[HF_META_SALVAGE];
  out->headstart_levels = m->tracks[HF_META_HEADSTART];
}
