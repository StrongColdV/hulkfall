// battle.c — see battle.h for the tick order and why it is that order.
#include "battle.h"

#include "engine/snd.h"
#include "game/waves.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The hull has weight. Accel and drag are lowered together so the top speed is
// unchanged -- equilibrium is accel/drag, and the clamp below only ever trims
// it -- while the time to reach that speed doubles, from about a third of a
// second to about two thirds. A ship that arrives at full speed instantly reads
// as a cursor; one that takes a moment to gather way and a moment to shed it
// reads as a ship, and the difference matters most when you are trying to stop
// beside something rather than through it.
//
// The cost is precision, which is why the change is modest: this is a game
// where the nose tracks the mouse and the hull strafes, and a hull that
// overruns every correction is worse than one that feels light.
#define HF_PLAYER_ACCEL 520.0f
#define HF_PLAYER_MAX_SPEED 260.0f
// And neither does it stop or turn like one. These two constants were measured
// on a fighter and were then applied to every hull in the game, which made a
// hundred-metre citadel as nimble as a scout: the player's own report is
// "корабль при этом очень быстрый", and they are right — mass has to cost
// something. The multiplier falls with the class, from a fighter's 1.0 to a
// capital's 0.55, and it is applied to thrust and to top speed and not to the
// turn rate (which the manoeuvring thrusters already govern).
static float player_mass_mul(const hf_battle *b) {
  const int size = b->player_design.size;
  if (size <= HF_SIZE_FIGHTER) return 1.0f;
  if (size == HF_SIZE_FRIGATE) return 0.88f;
  if (size == HF_SIZE_DESTROYER) return 0.76f;
  if (size == HF_SIZE_CRUISER) return 0.65f;
  return 0.55f;
}

// How hard she pushes, as opposed to how fast she ends up going.
//
// These were one number and they are two, and separating them is the whole of
// "тяжёлое движение кораблей". A ship's *weight* is not its top speed — ours was
// already in the reference's league, a hundred-metre hull at 1.4 of its own
// lengths a second against a StarSector cruiser's two — it is how long it takes
// to get there and how long it takes to stop. Measured against the reference
// frames, a capital there spends seconds coming up to speed; ours spent half a
// second, because the acceleration had been tuned on a fighter and then applied
// to everything. So thrust falls much faster with the class than top speed does,
// and a capital now takes about two and a half seconds to reach its own maximum
// and coasts for a long way when the key is released.
static float player_thrust_mul(const hf_battle *b) {
  const int size = b->player_design.size;
  if (size <= HF_SIZE_FIGHTER) return 1.0f;
  if (size == HF_SIZE_FRIGATE) return 0.50f;
  if (size == HF_SIZE_DESTROYER) return 0.30f;
  if (size == HF_SIZE_CRUISER) return 0.19f;
  return 0.12f;
}

// And how fast the bow comes round. A hundred metres of hull does not pivot like
// a dart: the manoeuvring thrusters are the same size on every class here, and
// what changes is the lever arm they are fighting.
static float player_turn_mul(const hf_battle *b) {
  const int size = b->player_design.size;
  if (size <= HF_SIZE_FIGHTER) return 1.0f;
  if (size == HF_SIZE_FRIGATE) return 0.75f;
  if (size == HF_SIZE_DESTROYER) return 0.55f;
  if (size == HF_SIZE_CRUISER) return 0.40f;
  return 0.30f;
}
// How hard the hull is slowed by nothing at all. The user asked for the ship to
// be inertial, and this is the whole of it: at 1.85 the term below settles the
// hull at accel/drag — 281 units a second — so releasing the thrust stops the
// ship inside a fifth of a second and a warship in vacuum handles like a car.
// At 0.15 the drag-free terminal speed is 3467, well past the 260 cap, so the cap
// governs ordinary flight and letting go coasts instead of braking. Not zero:
// a hull that never loses anything drifts for the rest of the run after one
// mistake, and the number is small enough to be momentum and large enough to be
// a game.
#define HF_PLAYER_DRAG 0.15f
#define HF_PLAYER_TURN 7.0f
// Astern, on the forward manoeuvring thrusters: a third of the ahead power, and
// that is the whole of it. See tick_player.
#define HF_PLAYER_REVERSE_FRACTION 0.34f
#define HF_PLAYER_SHIELD 140.0f
#define HF_PLAYER_ARMOR 160.0f
// Points of shield per second once the delay has elapsed. Fast enough that
// disengaging for a few seconds is worth doing, slow enough that it is not a
// way to ignore damage.
#define HF_PLAYER_SHIELD_REGEN 11.0f

// Enemy population and how it grows. Milestone 4 replaces this curve with a
// real wave timeline; for now it only has to make the guns worth watching.
#define HF_ENEMY_TARGET_BASE 22
#define HF_ENEMY_TARGET_PER_MIN 34
#define HF_ENEMY_TARGET_CAP 150
#define HF_SPAWN_RING_MIN 780.0f
#define HF_SPAWN_RING_MAX 1050.0f
#define HF_SPAWN_INTERVAL 0.34f

// ── setup ────────────────────────────────────────────────────────────────────

// Enemy stat lines. Sets the numbers and nothing else. It used to memset the
// whole enemy first, which silently wiped the hull that hf_battle_spawn_enemy
// had just attached — the swarm existed, moved, and was invisible.
//
// Standoff is set for every faction rather than only the ones that keep their
// distance, because the role is now decided by size: a kiter or a brawler from
// a faction that never used to do either would otherwise hold station at zero
// and fly straight through the player.
// What everything that is not the player shoots with.
//
// One weapon, the blaster, for every faction and every class. That is a
// deliberate starting point rather than an unfinished table: the weapon layer is
// being rebuilt around two guns — the player's autocannon and machine gun, and
// the blaster everything else carries — and a faction table full of nine
// different rounds would be nine balances to keep honest while the shape of a
// fight is still moving. The factions still differ in how they *fly* and how much
// of the flight time they account for (see `lead` below); they will differ in
// what they shoot once the blaster has been measured on its own.
//
// Damage is deliberately *not* taken from the table. `e->shot_damage` is what
// every balance number in this project was measured against. What comes from the
// weapon is how the round flies and what it looks like: speed, calibre, round
// type, colour, how many pellets, how wide the cone, whether it bursts.
static const uint8_t WEAPONS_SMALL[HF_FACTION_COUNT][3] = {
    {HF_WPN_BLASTER, HF_WPN_BLASTER, HF_WPN_BLASTER},       // pirate
    {HF_WPN_BLASTER, HF_WPN_BLASTER, HF_WPN_BLASTER},       // hegemony
    {HF_WPN_BLASTER, HF_WPN_BLASTER, HF_WPN_BLASTER},       // tri
    {HF_WPN_BLASTER, HF_WPN_BLASTER, HF_WPN_BLASTER},       // ludd
    {HF_WPN_BLASTER, HF_WPN_BLASTER, HF_WPN_BLASTER},       // remnant
    // The living faction, which had no row at all: the table is indexed by
    // faction and the swarm is the last of the six, so every grown hull in the
    // game carried row zero — an autocannon — and the faction that is supposed
    // to be the strangest thing in it fired the most ordinary gun there is.
    {HF_WPN_BLASTER, HF_WPN_BLASTER, HF_WPN_BLASTER},       // swarm
};

static const uint8_t WEAPONS_BIG[HF_FACTION_COUNT][3] = {
    {HF_WPN_BLASTER, HF_WPN_BLASTER, HF_WPN_BLASTER},       // pirate
    {HF_WPN_BLASTER, HF_WPN_BLASTER, HF_WPN_BLASTER},       // hegemony
    {HF_WPN_BLASTER, HF_WPN_BLASTER, HF_WPN_BLASTER},       // tri
    {HF_WPN_BLASTER, HF_WPN_BLASTER, HF_WPN_BLASTER},       // ludd
    {HF_WPN_BLASTER, HF_WPN_BLASTER, HF_WPN_BLASTER},       // remnant
    {HF_WPN_BLASTER, HF_WPN_BLASTER, HF_WPN_BLASTER},       // swarm
};

static void configure_enemy(hf_enemy *e, int design_idx, hf_faction faction, hf_size_class size, hf_rng *rng) {
  e->design_idx = (uint8_t)design_idx;
  e->spawn_anim = 1.0f;

  const bool big = size >= HF_SIZE_DESTROYER;

  // The role comes first, because it decides two things the faction table below
  // no longer does: how far this hull wants to be from the player, and what it
  // carries. The faction colours both from there.
  e->ai = (uint8_t)hf_enemy_role_for(faction, size);
  e->standoff = hf_enemy_role_standoff((hf_ai_kind)e->ai, faction);

  switch (faction) {
    case HF_FACTION_PIRATE:
      // In your face, by preference: the distance is the role's now, and the
      // pirate's share of it lives in hf_enemy_role_standoff — 0.82 of whatever
      // the job asks for. It used to be a number here, and 170/230 was the first
      // value of it: it let a pirate hold its distance, which is not what a
      // pirate does.
      e->speed = big ? 120.0f : 175.0f;
      e->turn_rate = 2.6f;
      // Small pirates shoot now. They used to carry `fire_rate = 0`, so the
      // whole first stretch of the game could only be lost to ramming and an
      // idle ship survived all of it. Their guns are the worst in the game —
      // slow, barely aimed, and fired from close range — which is what a
      // scavenged mount on a fighter is.
      e->fire_rate = big ? 1.9f : 2.6f;
      e->lead = 0.20f; // scavenged guns, no fire control to speak of
      // A pirate's gun is a threat, not a sentence. At 1.35 s and nine damage
      // a volley, the opening wave deleted a charging fighter in twelve
      // seconds without it killing anything at all — measured on the bot that
      // flies straight in. Slower and lighter leaves the ram as what a pirate
      // actually kills you with, which is the faction's whole character.
      e->shot_damage = big ? 9.0f : 5.0f;
      e->shot_speed = 250.0f;
      // Raised when level one stopped mixing in Ludd and Hegemony. Ludd
      // carries the heaviest contact damage in the game, and taking three of
      // the five non-living factions out of the level took about a third of
      // the ramming pressure with them: an idle ship went from dying inside a
      // minute to surviving past three. The first attempt at this raised the
      // population instead, which restores the danger to a stationary ship and
      // triples the kill count for one that moves — more targets, not more
      // pressure. This is the lever that does not add targets.
      e->contact_dps = big ? 70.0f : 54.0f;
      break;
    case HF_FACTION_HEGEMONY:
      e->speed = big ? 96.0f : 140.0f;
      e->turn_rate = 1.9f;
      e->fire_rate = 1.1f;
      e->lead = 0.50f; // disciplined: this is the faction that calculates
      e->shot_damage = 13.0f;
      e->shot_speed = 300.0f;
      e->contact_dps = 34.0f;
      break;
    case HF_FACTION_TRI:
      e->speed = big ? 190.0f : 285.0f;
      e->turn_rate = 3.4f;
      e->fire_rate = 0.85f;
      e->lead = 0.45f; // sleek and computerised
      e->shot_damage = 11.0f;
      e->shot_speed = 310.0f;
      e->contact_dps = 22.0f;
      break;
    case HF_FACTION_LUDD:
      e->speed = big ? 84.0f : 118.0f;
      e->turn_rate = 1.5f;
      e->fire_rate = 2.1f;
      e->lead = 0.10f; // built to be rebuilt, not to aim
      e->shot_damage = 7.0f;
      e->shot_speed = 240.0f;
      e->contact_dps = 46.0f;
      break;
    case HF_FACTION_SWARM:
      // Grown, not built: no standoff worth the name, quick, and always
      // closing. It had no case here either, so the living level flew on the
      // remnant's numbers — a faction that is quick to learn and slow to
      // master, which is a description of a machine, not of something hungry.
      e->speed = big ? 210.0f : 320.0f;
      e->turn_rate = 4.4f;
      e->fire_rate = 1.1f;
      e->lead = 0.30f;
      e->shot_damage = 10.0f;
      e->shot_speed = 270.0f;
      e->contact_dps = big ? 50.0f : 34.0f;
      break;
    case HF_FACTION_REMNANT:
    default:
      e->speed = big ? 200.0f : 300.0f;
      e->turn_rate = 4.0f;
      e->fire_rate = 1.3f;
      e->lead = 0.35f; // grown, not trained: quick to learn, slow to master
      e->shot_damage = 10.0f;
      e->shot_speed = 285.0f;
      e->contact_dps = 28.0f;
      break;
  }
  e->xp = 2.5f + 5.0f * (float)size;

  // Two ships of the same hull are not the same ship.
  //
  // Every enemy of a faction and size used to fly at exactly the same speed, so
  // a wave arrived as one wall and withdrew as one line: nothing in the fight
  // was ever out of position. The spread is drawn once per hull at spawn from
  // the run's own generator, so the same seed still fields the same fleet, and
  // it is drawn for the muzzle velocity too — which is what makes a volley
  // arrive as separate rounds rather than as one curtain.
  e->speed *= hf_rng_range(rng, 0.86f, 1.18f);
  e->shot_speed *= hf_rng_range(rng, 0.88f, 1.14f);

  // What the hull carries, chosen for its role rather than for its faction.
  //
  // The pool is still the faction's own table — a pirate's guns are scavenged,
  // TRI's do not miss — but which of them a hull takes, and how many, is the
  // role's decision: a brawler takes the short guns because it means to be
  // close, a kiter takes the long ones because it does not, and a capital takes
  // all three. A fighter, which is a gun with an engine, keeps one.
  {
    const int f = (faction >= 0 && faction < HF_FACTION_COUNT) ? (int)faction : 0;
    const uint8_t *pool = big ? WEAPONS_BIG[f] : WEAPONS_SMALL[f];
    // Longest reach first. Reach is speed times life: the distance a round gets
    // before it expires, which is the number that decides whether a gun can be
    // used from where the role wants to sit.
    uint8_t sorted[3] = {pool[0], pool[1], pool[2]};
    for (int i = 0; i < 3; i++) {
      for (int j = i + 1; j < 3; j++) {
        const float ri = hf_weapon_reach(&HF_WEAPONS[sorted[i]]);
        const float rj = hf_weapon_reach(&HF_WEAPONS[sorted[j]]);
        if (rj > ri) {
          const uint8_t t = sorted[i];
          sorted[i] = sorted[j];
          sorted[j] = t;
        }
      }
    }
    // How many guns, and which: the fit follows the hardpoints the hull has —
    // a fighter is a gun with an engine, a capital is a battery — and the role
    // decides which end of the table they come from. A brawler takes the short
    // guns because it means to be close; a kiter the long ones because it does
    // not; an orbiter the middle one, with the long gun behind it for the far
    // side of its own circle.
    const int hardpoints = size <= HF_SIZE_FIGHTER ? 1 : (size >= HF_SIZE_CAPITAL ? 3 : 2);
    uint8_t order[3];
    switch (e->ai) {
      case HF_AI_BRAWL:
        order[0] = sorted[2]; order[1] = sorted[1]; order[2] = sorted[0];
        break;
      case HF_AI_KITE:
        order[0] = sorted[0]; order[1] = sorted[1]; order[2] = sorted[2];
        break;
      case HF_AI_ORBIT:
        order[0] = sorted[1]; order[1] = sorted[0]; order[2] = sorted[2];
        break;
      case HF_AI_SEEK:
      default:
        order[0] = sorted[2]; order[1] = sorted[1]; order[2] = sorted[0];
        break;
    }
    e->n_guns = 0;
    e->gun = 0;
    for (int k = 0; k < hardpoints; k++) e->guns[e->n_guns++] = order[k];
    e->mount = 0;
  }
  e->fire_cd = hf_rng_range(rng, 0.2f, 1.4f);
}

void hf_battle_configure_enemy_for_test(hf_enemy *e, hf_faction faction, hf_size_class size, hf_rng *rng) {
  memset(e, 0, sizeof *e);
  configure_enemy(e, 0, faction, size, rng);
}

// The mount a fitted gun is bolted to, or NULL for a hull that declares none.
static const hf_hardpoint *gun_mount(const hf_battle *b, int slot) {
  const hf_weapon *w = &b->weapons[slot];
  const hf_ship_design *d = b->player.design;
  if (!d || w->hardpoint < 0 || w->hardpoint >= d->n_hardpoints) return NULL;
  return &d->hardpoints[w->hardpoint];
}

// Give every gun the mount it is bolted to. The fit is a list of mounts in the
// hull's own order — the first gun goes in the first mount — so a card that
// replaces a weapon leaves the *mount* where it was, and the ship's armament is
// the same three places with different things in them.
void hf_battle_rebind_mounts(hf_battle *b) {
  const int n_hp = b->player.design ? b->player.design->n_hardpoints : 0;
  for (int i = 0; i < HF_WEAPON_SLOTS; i++) b->weapons[i].hardpoint = (i < n_hp) ? (int8_t)i : -1;
  b->mount_cap = n_hp > 0 ? n_hp : HF_WEAPON_SLOTS;
  if (b->n_weapons > b->mount_cap) b->n_weapons = b->mount_cap;
}

// Whether a gun in a beam nest is masked by one of the ship's own centre-line
// mounts swung out over that side. See hf_nest_masked for the rule; this is the
// half of it that needs to know what the rest of the fit is doing.
static bool nest_is_masked(const hf_battle *b, const hf_hardpoint *nest) {
  if (!nest || nest->side == 0) return false;
  const float nose = b->player.rot - 1.5707963f;
  for (int i = 0; i < b->n_weapons; i++) {
    const hf_hardpoint *other = gun_mount(b, i);
    if (!other || other->side != 0) continue;
    float laid = b->weapons[i].aim - nose;
    while (laid > 3.14159265f) laid -= 6.28318531f;
    while (laid < -3.14159265f) laid += 6.28318531f;
    if (hf_nest_masked(nest->side, laid)) return true;
  }
  return false;
}


bool hf_battle_init(hf_battle *b, SDL_Renderer *ren, uint64_t seed, const char *bot, const hf_meta *meta) {
  memset(b, 0, sizeof *b);
  b->seed = seed;
  b->bot = bot ? bot : "idle";
  {
    // HF_CARDS=0 hides the card screens and the experience bar with them: the
    // level is still earned and still counted, the upgrade is refused. Set by
    // the launcher, read once per run, and the default is the game's own.
    const char *e = SDL_getenv("HF_CARDS");
    b->progression = !(e && e[0] == '0');
  }
  // Nothing is waiting for a mount. Zero is a real mod (`MINI BLAST`) and a real
  // weapon (`AUTOCANNON`), so "none" has to be said out loud.
  b->pending_mod = HF_WMOD_COUNT;
  hf_rng_seed(&b->rng, seed, 0xba771e);
  // The cosmetic stream. A different constant, so the two do not walk in step
  // and a burst of sparks cannot correlate with a burst of damage rolls.
  hf_rng_seed(&b->fx_rng, seed, 0x5eedf0);

  if (meta) {
    hf_meta_bonus_of(meta, &b->bonus);
    b->ship_index = (int)meta->selected_ship;
  } else {
    // A clean run: multipliers of one and the default hull.
    hf_meta_bonus_of(NULL, &b->bonus);
    b->ship_index = 0;
  }
  if (b->ship_index < 0 || b->ship_index >= HF_PLAYER_SHIPS_N) b->ship_index = 0;

  hf_debris_pool_init(&b->debris);
  hf_fx_init(&b->fx);
  hf_proj_pool_init(&b->shots);
  hf_strike_pool_init(&b->strikes);
  hf_enemy_pool_init(&b->enemies);
  hf_loot_pool_init(&b->loot);
  hf_chest_pool_init(&b->chests);
  hf_stats_recompute(&b->stats, b->passives);
  b->stats_prev = b->stats;
  b->level = 1;
  b->xp = 0.0f;
  b->xp_next = 12.0f;
  b->pickup_radius = b->stats.pickup_radius;

  b->query_cap = HF_ENEMY_MAX;
  b->query_buf = malloc((size_t)b->query_cap * sizeof(int));
  if (!b->query_buf) return false;
  if (!hf_spatial_init(&b->hash, HF_SPATIAL_CELL, HF_ENEMY_HASH_BUCKETS, HF_ENEMY_MAX)) return false;

  // Drawn hulls, if there are any. Not an error when there are not: the
  // generated roster is still complete and still what every faction but one
  // uses, which is what "keep them in the tree but do not use them" means.
  //
  // Looked for beside the executable first, the same way the sounds are.
  {
    hf_hull_art_set *set = &b->art;
    memset(set, 0, sizeof *set);
    // The binary lives at the top of the build tree and Godot runs from the
    // project root, so both are relative to the working directory. Tried in
    // order and the first that yields anything wins; an empty registry is the
    // normal case and not a failure — except in the fourth case here, which is
    // the bridge check run from `godot/ext` by the extension's own Makefile.
    // Without it that check started every battle with no drawn hulls in it and
    // reported "failed to start", which it did for long enough that the check
    // was not being run at all.
    static const char *DIRS[] = {"assets/ships/pirate", "../assets/ships/pirate", "godot/../assets/ships/pirate",
                                 "../../assets/ships/pirate"};
    for (int i = 0; i < 4 && set->n == 0; i++) hf_hull_art_load(set, DIRS[i]);
    // And the player's own drawn hulls, from their own directory: appended rather
    // than loaded, because one directory is one roster and a hull the player
    // flies must not also turn up as an enemy.
    static const char *PLAYER_DIRS[] = {"assets/ships/player", "../assets/ships/player",
                                        "godot/../assets/ships/player", "../../assets/ships/player"};
    for (int i = 0; i < 4; i++) hf_hull_art_add(set, PLAYER_DIRS[i]);
  }
  b->art_start = -1;

  // The player's hull comes from the roster, so the hangar's choice means
  // something. Each is generated with its own faction's silhouette, which is
  // what makes two starting ships look different and not merely shoot
  // different.
  {
    const hf_player_ship *ps = hf_player_ship_at(b->ship_index);
    // The hull the player flies: a drawing from the art registry when the ship
    // names one, a generated hull otherwise. The registry is loaded above, before
    // this — a player hull that is not in it yet is a silently generated hull
    // with the wrong name on it.
    const int drawn = ps->hull ? hf_hull_art_find(&b->art, ps->hull) : -1;
    if (drawn >= 0) {
      if (!hf_hull_art_design(&b->art.items[drawn], ren, &b->player_design, b->seed, ps->faction)) return false;
    } else if (!hf_ship_generate(&b->player_design, ren, &b->rng, ps->faction, ps->size)) {
      return false;
    }
  }

  // Where the run's ladder starts, and it is the *hull's* rung rather than the
  // bottom one. The ladder was written when every run began in a fighter, so
  // "step zero" and "the hull you are flying" were the same thing; the reserve
  // hull is a frigate, and a first boss kill that rebuilt it into a frigate
  // again was a reward that did nothing visible — measured, 49 modules to 49.
  //
  // A hull already at the top of the ladder has nowhere to climb, so its step is
  // parked past the end rather than at the last rung: leaving it at the top rung
  // let one more boss kill "grow" a capital into the same capital, which is a
  // reward that does nothing and a `growth_step` that lies about it.
  b->growth_step = (int)b->player_design.size >= HF_SIZE_CAPITAL ? 4 : (int)b->player_design.size;

  hf_ship_attach(&b->player, &b->player_design, 0.0f, 0.0f, 0.0f);
  // How many mounts the hull has, before anything is fitted to it: the opening
  // fit is clamped to that number, and a hull with three mounts does not get a
  // fourth gun because the table it came from had room for six.
  hf_battle_rebind_mounts(b);
  b->player.shield_max = HF_PLAYER_SHIELD;
  b->player.shield = HF_PLAYER_SHIELD;
  // The budget, then the plates that carry it. Armour is per module now, so
  // setting the pool alone leaves every module holding the share it was given
  // at attach time — which is a bar that reads full and a hull that is not
  // armoured at all.
  b->player.armor_max = HF_PLAYER_ARMOR;
  hf_ship_distribute_armor(&b->player);
  hf_ship_refresh_armor(&b->player);

  // The starting kit is deliberately thin: two guns and four empty slots. The
  // rest of the arsenal arrives as cards, which is what makes the card screen
  // the most important thing in the run rather than a footnote to it.
  // The opening hand comes from the chosen hull. The flywheel of this genre is
  // kill -> salvage -> level -> a better gun -> more kills, and it has to be
  // able to start: with too thin an opening the measured result was a cautious
  // pilot who fought for five minutes, killed four things and never reached
  // level two.
  {
    // One gun, and it is the hull's own: the first weapon in the ship's table is
    // its signature mount, and the rest of the kit is earned. Starting with
    // three mounts full meant the first three level-ups had nothing to decide —
    // there was no room to fit anything — so the build was settled before the
    // first card was drawn. Starting with one makes the first card the decision
    // it was meant to be, and the ship still never starts unarmed.
    // The whole kit, which is what it always was. Cutting it to one gun was
    // tried and measured: a scout with a single autocannon killed nothing at all
    // in two minutes of duelling, and with the starter forced to the kit's
    // kinetic mount — a railgun — it still killed nothing. A light round is
    // refused outright by heavy plate and a railgun alone cannot keep up with a
    // swarm, so the opening kit needs both a round that bites and a mount that
    // fires often. One gun can come back when the enemy roster is tuned around
    // it; the measurement that says so is in docs/plan.md.
    const hf_player_ship *ps = hf_player_ship_at(b->ship_index);
    b->n_weapons = 0;
    for (int i = 0; i < ps->n_start && b->n_weapons < b->mount_cap; i++) {
      if (ps->start[i] >= HF_WPN_COUNT) continue;
      hf_weapon_init(&b->weapons[b->n_weapons], ps->start[i]);
      b->n_weapons++;
    }
    if (b->n_weapons == 0) {
      hf_weapon_init(&b->weapons[b->n_weapons], HF_WPN_AUTOCANNON);
      b->n_weapons = 1;
    }
    // The fit is built, so now each gun can be told which of the hull's mounts
    // it went into — and how many mounts there are at all, which is what clamps
    // the fit. It has to happen after the opens above, because hf_weapon_init
    // puts a gun nowhere.
    hf_battle_rebind_mounts(b);
    // A bench hook, not a feature, and nothing in the game sets it: the fuse
    // guard in hf_bridge_check needs an enemy capital to come apart inside a
    // run, and whether a bot's *random* build gets there is a lottery —
    // measured, one seed in twelve, and adding one card to the pool moved it.
    // The guard's claim is about a hull breaking up, not about the bot's luck,
    // so it asks for a fit that can reach a capital. It is also the switch that
    // answers "does the build matter at all" from the other side.
    {
      // Read every time rather than cached: a bench run sets it between runs,
      // and a value cached at the first battle of the process is a value the
      // harness set after that battle had already started.
      const char *e = SDL_getenv("HF_FUSE_FIT");
      int fuse_fit = (e && e[0]) ? atoi(e) : 0;
      if (fuse_fit > HF_WEAPON_MAX_LEVEL) fuse_fit = HF_WEAPON_MAX_LEVEL;
      if (fuse_fit > 1) {
        for (int i = 0; i < b->n_weapons; i++) b->weapons[i].level = (uint8_t)fuse_fit;
      }
    }
  }


  // The enemy roster: every faction at three sizes, then one capital per boss.
  b->n_designs = 0;
  {
    // The small hulls are what the player spends the run killing, so they come
    // first and there are three of them.
    static const hf_size_class sizes[3] = {HF_SIZE_FIGHTER, HF_SIZE_FRIGATE, HF_SIZE_DESTROYER};
    for (int f = 0; f < HF_FACTION_COUNT && b->n_designs < HF_BOSS_DESIGN_BASE; f++) {
      for (int s = 0; s < 3 && b->n_designs < HF_BOSS_DESIGN_BASE; s++) {
        if (hf_ship_generate(&b->designs[b->n_designs], ren, &b->rng, (hf_faction)f, sizes[s])) b->n_designs++;
      }
    }
  // The drawn hulls, all of them, after the generated roster and before the
  // bosses. They are ordinary enemies as far as anything downstream is
  // concerned; what keeps a drawn dreadnought out of the first thirty seconds
  // is the wave's own size ceiling, which is where that decision already lived.
  //
  // Every hull in the directory goes in, not one per size class. The faction
  // slots above can hold three of them and that is why only three appeared:
  // the roster had one slot per faction per size and the drawings had nowhere
  // to go.
  b->art_start = b->n_designs;
  if (b->art.n > 0 && b->art_start < HF_BOSS_DESIGN_BASE) {
    for (int i = 0; i < b->art.n && b->n_designs < HF_BOSS_DESIGN_BASE; i++) {
      if (hf_hull_art_design(&b->art.items[i], ren, &b->designs[b->n_designs],
                             b->seed + 7919u * (uint64_t)(i + 1), HF_FACTION_PIRATE)) {
        b->n_designs++;
      }
    }
  }

    // Boss hulls: the named ships, one per roster entry, generated at the
    // fixed base index so that boss N always maps to design
    // HF_BOSS_DESIGN_BASE + N. These take no random stream at all, so a boss
    // is the same ship in every run of every seed.
    for (int i = 0; i < HF_BOSSES_N && HF_BOSS_DESIGN_BASE + i < HF_BATTLE_DESIGNS; i++) {
      const int idx = HF_BOSS_DESIGN_BASE + i;
      if (idx >= b->n_designs) b->n_designs = idx + 1;
      const hf_named_hull *h = hf_boss_hull(i);
      if (!h || !hf_named_hull_generate(&b->designs[idx], ren, HF_BOSSES[i].named)) return false;
    }
    // And the rest of the named hulls, for the elite slots.
    for (int i = 0; i < HF_NAMED_HULLS_N && HF_NAMED_DESIGN_BASE + i < HF_BATTLE_DESIGNS; i++) {
      const int idx = HF_NAMED_DESIGN_BASE + i;
      if (idx >= b->n_designs) b->n_designs = idx + 1;
      if (!hf_named_hull_generate(&b->designs[idx], ren, i)) return false;
    }
    // A failure to fill any of the small slots would leave holes in the table.
    for (int i = 0; i < HF_BOSS_DESIGN_BASE; i++) {
      if (!b->designs[i].sprite) return false;
    }
  }
  if (b->n_designs == 0) return false;
  b->boss_enemy = -1;
  b->boss_phase_seen = -1;

  // The carrier's contribution: modest multipliers, and a few levels already
  // banked. Applied through the same scaling path an in-run upgrade uses, so
  // there is exactly one place where a hull gets tougher.
  if (b->bonus.module_mul != 1.0f || b->bonus.shield_mul != 1.0f) {
    hf_ship_scale(&b->player, b->bonus.module_mul, b->bonus.shield_mul, b->bonus.shield_mul);
  }
  for (int i = 0; i < b->bonus.headstart_levels; i++) {
    b->pending_levels++;
    b->levels_gained++;
  }
  if (b->bonus.headstart_levels > 0) {
    // The banked levels are spent immediately, from the run's own stream, so a
    // head start is still deterministic.
    b->level += b->bonus.headstart_levels;
    // And the offer only when there are cards in this run. Without that test the
    // card screen opened at the start of *every* run for anyone who had put
    // salvage into the head-start track — measured, `HF_CARDS=0` set by the
    // launcher and a card screen on screen anyway, because the flag was honoured
    // by the level-up path and not by this one. The levels are still taken and
    // still counted; only the offer is dropped, which is what the switch says it
    // does.
    if (b->progression) {
      hf_cards_build(b->cards, &b->rng, b->weapons, b->n_weapons, b->passives);
      b->choosing = true;
    }
  }

  b->zoom = 1.35f;
  b->cam_x = 0.0f;
  b->cam_y = 0.0f;
  b->spawn_cd = 0;
  b->spawn_enabled = true;
  b->persist_meta = true;
  // A bench hook, not a feature. Two entry points that both seed the same run
  // have produced different runs, and the only way to tell a real divergence
  // from a difference in what was loaded before the battle started is to print
  // the state the battle started from.
  if (getenv("HF_DBG_INIT")) {
    fprintf(stderr, "init: seed %llu bot %s designs %d art %d start %d player_hull %llu rng %016llx\n",
            (unsigned long long)b->seed, b->bot, b->n_designs, b->art.n, b->art_start, (unsigned long long)(b->player.design ? b->player.design->seed : 0),
            (unsigned long long)b->rng.state);
  }
  return true;
}

void hf_battle_free(hf_battle *b, SDL_Renderer *ren) {
  for (int i = 0; i < HF_ENEMY_MAX; i++) {
    if (b->enemies.items[i].ship.design) hf_ship_detach(&b->enemies.items[i].ship);
  }
  hf_ship_detach(&b->player);
  hf_ship_design_free(&b->player_design);
  for (int i = 0; i < b->n_designs; i++) hf_ship_design_free(&b->designs[i]);
  // After the designs, because a drawn hull's sprite wraps the surface the
  // registry owns and the sprites have to go first.
  hf_hull_art_free(&b->art);
  hf_debris_pool_free(&b->debris, ren);
  hf_spatial_free(&b->hash);
  free(b->query_buf);
  b->query_buf = NULL;
  b->n_designs = 0;
}

// ── spawning ─────────────────────────────────────────────────────────────────

hf_enemy *hf_battle_spawn_enemy(hf_battle *b, SDL_Renderer *ren, int design_idx, float radius) {
  if (design_idx < 0 || design_idx >= b->n_designs) return NULL;

  hf_enemy *e = hf_enemy_claim(&b->enemies, b->player.x, b->player.y);
  if (!e) return NULL;

  const float ang = hf_rng_range(&b->rng, 0.0f, 6.2831853f);
  const float x = b->player.x + cosf(ang) * radius;
  const float y = b->player.y + sinf(ang) * radius;

  hf_ship_design *d = &b->designs[design_idx];
  hf_ship_attach(&e->ship, d, x, y, hf_rng_range(&b->rng, 0.0f, 6.2831853f));
  configure_enemy(e, design_idx, d->faction, d->size, &b->rng);
  e->ship.x = x;
  e->ship.y = y;
  b->enemies.spawned++;
  return e;
}

// ── lookups ──────────────────────────────────────────────────────────────────

int hf_battle_nearest_enemy(const hf_battle *b, float x, float y, float max_range) {
  hf_battle *m = (hf_battle *)b;
  const int n = hf_spatial_query(&b->hash, x, y, max_range, m->query_buf, m->query_cap);

  int best = -1;
  float best_d2 = max_range * max_range;
  for (int i = 0; i < n; i++) {
    const hf_enemy *e = &b->enemies.items[m->query_buf[i]];
    if (!e->alive || e->ship.destroyed) continue;
    const float dx = e->ship.x - x, dy = e->ship.y - y;
    const float d2 = dx * dx + dy * dy;
    if (d2 < best_d2) {
      best_d2 = d2;
      best = m->query_buf[i];
    }
  }
  return best;
}

// The strike-craft layer's view of the battle: the two sides, the two pools it
// fires into, and the run's own generator. Rebuilt at each call rather than
// cached in the battle struct — it is six pointers and a position, and a cached
// copy would be one more place for the player's position to go stale.
static hf_strike_ctx strike_ctx(hf_battle *b) {
  const hf_strike_ctx c = {
      .player = &b->player,
      .enemies = &b->enemies,
      .shots = &b->shots,
      .fx = &b->fx,
      .rng = &b->rng,
      .listener_x = b->player.x,
      .listener_y = b->player.y,
  };
  return c;
}

// How big a bang a module makes when it goes.
//
// Deliberately uneven. A reactor or a fuel bunker coming apart should be a
// moment; a plate of armour should be a chip. Uniform bursts would make every
// hit feel the same, which is the opposite of what a damage model is for.
static float module_blast_radius(uint8_t kind) {
  switch (kind) {
    case HF_CELL_REACTOR: return 52.0f;
    case HF_CELL_FUEL: return 32.0f;
    case HF_CELL_BRIDGE: return 28.0f;
    case HF_CELL_ENGINE: return 24.0f;
    case HF_CELL_WEAPON: return 19.0f;
    case HF_CELL_ARMOR: return 11.0f;
    // A spar is the toughest thing aboard after the reactor, and a magazine is
    // deliberately fragile: both are meant to be found and exploited.
    case HF_CELL_SPAR: return 40.0f;
    case HF_CELL_ARMOR_HEAVY: return 34.0f;
    case HF_CELL_MAGAZINE: return 16.0f;
    // Big and lightly built: a hangar is a hole in the hull with a deck in it,
    // so it dies faster than the armour around it. That is the trade a carrier
    // makes -- reach, paid for in vulnerability.
    case HF_CELL_HANGAR: return 22.0f;
    default: return 9.0f;
  }
}

// How wide a hit is when the thing that hit has no width of its own: a blast,
// a chain jump, a shockwave front, a hull grinding against another hull. A round
// passes its radius and a beam its half-width, because both of those are shapes
// lying across the hull rather than points on it.
#define HF_HIT_REACH 3.0f

// The hit resolver, defined with the rest of the damage plumbing further down;
// the shockwave front needs it the moment it passes over a hull.
// `out` may be NULL; a caller that owns a projectile needs it, because a
// ricochet has to come back to whoever is going to turn the round around.
//
// `reach` is how wide the thing that hit is. A traced beam passes its own
// half-width, because a hull the beam is visibly lying across is a hull the beam
// hit — a beam is a shape lying on the hull, and it was the one weapon whose
// damage was narrower than its picture. Everything else passes HF_HIT_REACH and
// keeps the reach it has always had, because every balance number in this
// project was measured with that reach and widening it would quietly rebalance
// the guns in a change about a laser.
static bool apply_hit(hf_battle *b, SDL_Renderer *ren, hf_ship *ship, bool is_player, float wx, float wy, float amount,
                      float dirx, float diry, uint8_t pen, float reach, hf_hit_result *out);

// The bot's choice of what to shoot at.
//
// It used to be "the nearest enemy", which is the one thing a person never
// does: it walks past a wounded boss to plink at a fighter that happened to
// drift closer. Priority is what makes a bot a usable stand-in for a player
// when the thing being measured is whether the run is winnable at all.
static int bot_pick_target(hf_battle *b) {
  int best = -1;
  int best_rank = -1;
  float best_d2 = 1e18f;

  for (int i = 0; i < HF_ENEMY_MAX; i++) {
    const hf_enemy *e = &b->enemies.items[i];
    if (!e->alive || e->ship.destroyed) continue;
    const float dx = e->ship.x - b->player.x, dy = e->ship.y - b->player.y;
    const float d2 = dx * dx + dy * dy;
    if (d2 > 1500.0f * 1500.0f) continue;

    // A boss is worth crossing the field for; an elite is worth a detour; a
    // fighter is worth shooting only when nothing better is in reach.
    const int rank = e->tier == HF_TIER_BOSS ? 2 : (e->tier == HF_TIER_ELITE ? 1 : 0);
    if (rank > best_rank || (rank == best_rank && d2 < best_d2)) {
      best_rank = rank;
      best_d2 = d2;
      best = i;
    }
  }
  return best;
}

static void bot_input(hf_battle *b) {
  // No bot at all means a person is flying, and their input must be left
  // exactly as the caller set it.
  //
  // This used to fall into the same branch as "idle" and write zeros, which was
  // catastrophic in a way nothing could see: bot_input() runs at the top of the
  // tick and tick_player() reads the input at the bottom of it, while the host
  // fills the input in *after* stepping. So every tick erased what the player
  // had just sent, one step before anything would have used it, and the ship
  // flew itself while answering nothing. The Godot side was calling
  // reset_input() correctly and setting the axes correctly; the simulation was
  // throwing them away.
  //
  // "idle" still means an empty field with nobody at the controls, which is
  // what the headless balance runs need.
  if (!b->bot) return;
  if (strcmp(b->bot, "idle") == 0) {
    b->in_x = b->in_y = 0.0f;
    b->aim_valid = false;
    return;
  }

  // "duel" plays the way a person plays: it picks the target that matters,
  // stands off at a distance that makes sense for how big that target is, and
  // keeps moving. The other bots are deliberately worse — swarm charges in,
  // kite runs away — and they are how the difficulty curve is checked from
  // below.
  const bool duel = strcmp(b->bot, "duel") == 0;
  const int near = duel ? bot_pick_target(b) : hf_battle_nearest_enemy(b, b->player.x, b->player.y, 1400.0f);
  if (near < 0) {
    b->in_x = b->in_y = 0.0f;
    b->aim_valid = false;
    return;
  }
  const hf_ship *t = &b->enemies.items[near].ship;

  // A bot has no mouse, so it does what a person does with one: it points the
  // nose at where the target is going to be. Leading is the same problem for
  // both, solved in the same place.
  //
  // The target it aims at is the one the *weapons* layer has settled on rather
  // than whatever is nearest this frame. That mattered the moment mounts started
  // having a traverse rate: a turret on a ring cannot follow a target that
  // changes six times a second, so a bot whose aim flickered between the swarm's
  // members never brought its barrels to bear on any of them — measured, 37
  // shots in ninety seconds with a whole capital's armament.
  {
    const hf_ship *aim_target = t;
    const int sticky = b->focus_enemy;
    if (sticky >= 0 && sticky < HF_ENEMY_MAX && b->enemies.items[sticky].alive &&
        !b->enemies.items[sticky].ship.destroyed) {
      aim_target = &b->enemies.items[sticky].ship;
    }
    // The aim point is where the target *is*, and its velocity goes with it, so
    // that each gun can lead by its own muzzle velocity. It used to be a point
    // led here with a fixed "middling round speed" of 760 — which was wrong for
    // every gun in the table and visibly wrong the moment the rounds got slower:
    // measured, a bot with a 460 m/s gun aimed as if it were a 760 one and put
    // its shells a hull's length behind a crossing fighter.
    b->aim_x = aim_target->x;
    b->aim_y = aim_target->y;
    b->aim_vx = aim_target->vx;
    b->aim_vy = aim_target->vy;
    b->aim_valid = true;
  }

  float dx = t->x - b->player.x, dy = t->y - b->player.y;
  const float d = sqrtf(dx * dx + dy * dy) + 1e-3f;
  dx /= d;
  dy /= d;

  // The standoff has to clear the target's own hull.
  //
  // Measuring from the centre is what made the old bots useless against
  // anything large: 320 units from the middle of a destroyer is inside the
  // destroyer, so a bot that thought it was keeping its distance was actually
  // ramming a capital ship. `reach` is roughly the target's half-length.
  const float reach = t->design ? t->design->length * 0.5f : 40.0f;
  const float near_band = reach + (duel ? 190.0f : 120.0f);
  const float far_band = reach + (duel ? 420.0f : 300.0f);

  float radial;
  if (d > far_band) radial = 1.0f;
  else if (d < near_band) radial = -1.0f;
  else radial = (d - (near_band + far_band) * 0.5f) / ((far_band - near_band) * 0.5f);


  // Tangential term: keep moving, because a stationary ship is a dead one.
  float tangential = duel ? 1.15f : 1.0f;

  // A duel works towards the target's stern.
  //
  // Orbiting at a fixed radius crosses the target's firing arcs, which against
  // anything with real guns is the same as standing still in front of them.
  // The reason a capital ship is beatable is that it turns slowly, and the way
  // to use that is to stay behind it — so the orbit direction is chosen to
  // carry the ship towards the target's rear rather than being fixed.
  if (duel && t->design && t->design->length > 50.0f) {
    // Where the target's tail is, and which way round the circle leads there.
    const float tail_x = t->x - sinf(t->rot) * t->design->length * 0.5f;
    const float tail_y = t->y + cosf(t->rot) * t->design->length * 0.5f;
    const float to_tail_x = tail_x - b->player.x, to_tail_y = tail_y - b->player.y;
    // Sign of the cross product between "towards the target" and "towards its
    // tail": which way round to go to close on the stern.
    const float cross = dx * to_tail_y - dy * to_tail_x;
    if (cross < 0.0f) tangential = -tangential;
  }

  // Crowding overrides everything.
  //
  // The bot used to fly at its target through whatever was in the way, which
  // is how it died within seconds of the first boss arriving: it dived into a
  // warlord, its two escorts and thirty-odd escorts' worth of the wave, and no
  // amount of correct aiming survives that. A person backs out of a blob and
  // comes back when it has thinned; so does this now.
  int crowd = 0;
  {
    const float safe = 300.0f;
    for (int i = 0; i < HF_ENEMY_MAX; i++) {
      const hf_enemy *e = &b->enemies.items[i];
      if (!e->alive || e->ship.destroyed) continue;
      const float ex = e->ship.x - b->player.x, ey = e->ship.y - b->player.y;
      if (ex * ex + ey * ey < safe * safe) crowd++;
    }
  }
  // How much crowding is too much depends on what the player is flying.
  //
  // A flat threshold of two made the bot flee permanently from the second
  // level onwards, where forty hulls are alive at once: it finished a
  // twenty-two-minute run on eighty-nine kills as a fighter, having never
  // engaged anything. A capital can sit inside a swarm of fighters; a fighter
  // cannot.
  const int tolerance = 2 + b->player_design.n_mods / 10;
  if (duel && crowd > tolerance) {
    // Retreat scales with how bad it is, and the ship keeps sliding sideways
    // while it does, so backing off is not the same as turning tail.
    const float panic = fminf(1.0f, (float)(crowd - tolerance) * 0.30f);
    radial = fminf(radial, -panic);
    tangential = 1.0f + panic * 0.6f;
  }

  if (strcmp(b->bot, "swarm") == 0) {
    // Straight in, which is what a player does when they think they can win.
    radial = 1.0f;
    tangential = 0.35f;
  } else if (strcmp(b->bot, "spiral") == 0) {
    tangential = 1.4f;
    if (d > reach + 380.0f) radial = 1.0f;
    else if (d < reach + 200.0f) radial = -1.0f;
    else radial = 0.0f;
  }

  b->in_x = dx * radial - dy * tangential;
  b->in_y = dy * radial + dx * tangential;

  const float len = sqrtf(b->in_x * b->in_x + b->in_y * b->in_y);
  if (len > 1.0f) {
    b->in_x /= len;
    b->in_y /= len;
  }

  // A hull with mounts of its own is steered rather than pointed, and a bot has
  // to steer it: it has no hands, and the axes it just wrote mean "forward" and
  // "sideways" once the helm is in the player's hands. So the same intent is
  // expressed twice — as a course to hold and as a pair of thrusters — and the
  // hull is brought round onto the target, which is what a person does with a
  // ship whose guns are on rings and whose nests face aft.
  if (b->player.design && b->player.design->n_hardpoints > 0) {
    const float world_x = b->in_x, world_y = b->in_y;
    const float want = atan2f(t->x - b->player.x, -(t->y - b->player.y));
    float turn = want - b->player.rot;
    while (turn > 3.14159265f) turn -= 6.28318531f;
    while (turn < -3.14159265f) turn += 6.28318531f;
    // Proportional, clamped: a bot that slams the helm over is a bot that
    // circles its target instead of closing on it.
    b->in_turn = fmaxf(-1.0f, fminf(1.0f, turn * 2.0f));
    const float cr = cosf(b->player.rot), sr = sinf(b->player.rot);
    const float fwd = world_x * sinf(b->player.rot) - world_y * cosf(b->player.rot);
    const float lat = world_x * cr + world_y * sr;
    b->in_x = lat;
    b->in_y = -fwd;
  }
}

// ── shockwaves ───────────────────────────────────────────────────────────────

// Raises a ring. Size decides everything: a frigate popping is a shove, a
// capital going up is a battlefield event.
void hf_battle_raise_shockwave(hf_battle *b, float x, float y, float radius, float damage, bool flesh) {
  hf_shock *w = &b->shocks[b->shock_cursor];
  b->shock_cursor = (b->shock_cursor + 1) % HF_SHOCK_MAX;

  w->alive = true;
  w->x = x;
  w->y = y;
  w->radius = 0.0f;
  w->prev_radius = 0.0f;
  w->max_radius = radius;
  // Fast at first and slowing: a blast front, not a ripple.
  w->speed = radius * 2.4f;
  w->damage = damage;
  w->push = 140.0f + radius * 1.5f;
  w->life_max = w->life = 0.85f;
  w->flesh = flesh;
}

// Advances every ring and applies it to whatever it passes over.
//
// The swept test is the whole trick: a ring damages something only when that
// something lies between where the ring was last tick and where it is now, so
// each hull is struck exactly once as the front goes past it. Testing "inside
// the ring" instead would damage everything in the circle on every tick, which
// is not a shockwave, it is a grinder.
static void tick_shockwaves(hf_battle *b, SDL_Renderer *ren, float dt) {
  for (int i = 0; i < HF_SHOCK_MAX; i++) {
    hf_shock *w = &b->shocks[i];
    if (!w->alive) continue;

    w->life -= dt;
    w->prev_radius = w->radius;
    // Ease out: the front decelerates as it spreads.
    w->speed *= 1.0f / (1.0f + 1.6f * dt);
    w->radius += w->speed * dt;

    if (w->life <= 0.0f || w->radius >= w->max_radius) {
      w->alive = false;
      continue;
    }

    const float lo = w->prev_radius, hi = w->radius;
    const float falloff = 1.0f - w->radius / w->max_radius;

    // Hulls.
    for (int k = 0; k < HF_ENEMY_MAX; k++) {
      hf_enemy *e = &b->enemies.items[k];
      if (!e->alive || e->ship.destroyed) continue;
      const float dx = e->ship.x - w->x, dy = e->ship.y - w->y;
      const float d = sqrtf(dx * dx + dy * dy);
      if (d < lo || d > hi) continue;

      const float nx = d > 1e-3f ? dx / d : 1.0f, ny = d > 1e-3f ? dy / d : 0.0f;
      const float shove = w->push * falloff / (1.0f + (float)e->ship.design->size * 0.7f);
      e->ship.vx += nx * shove;
      e->ship.vy += ny * shove;
      // A ring does not stop at armour: it goes through the hull as a whole.
      apply_hit(b, ren, &e->ship, false, e->ship.x, e->ship.y, w->damage * falloff, nx, ny, HF_PEN_HEAVY,
               HF_HIT_REACH, NULL);
    }

    // The player is not exempt.
    if (!b->player.destroyed) {
      const float dx = b->player.x - w->x, dy = b->player.y - w->y;
      const float d = sqrtf(dx * dx + dy * dy);
      if (d >= lo && d <= hi) {
        const float nx = d > 1e-3f ? dx / d : 1.0f, ny = d > 1e-3f ? dy / d : 0.0f;
        b->player.vx += nx * w->push * falloff * 0.8f;
        b->player.vy += ny * w->push * falloff * 0.8f;
        apply_hit(b, ren, &b->player, true, b->player.x, b->player.y, w->damage * falloff * 0.6f, nx, ny, HF_PEN_HEAVY,
               HF_HIT_REACH, NULL);
      }
    }

    // Wreckage is swept by the same front, on the same swept test, so a body is
    // struck once as the wave goes past rather than shoved every tick it spends
    // inside the circle.
    hf_debris_shock(&b->debris, w->x, w->y, lo, hi, w->push * 0.9f, w->max_radius);

    // And it sweeps the air clean: a blast front takes incoming fire with it.
    for (int k = 0; k < HF_PROJ_MAX; k++) {
      hf_proj *p = &b->shots.items[k];
      if (!p->alive) continue;
      const float dx = p->x - w->x, dy = p->y - w->y;
      const float d = sqrtf(dx * dx + dy * dy);
      if (d >= lo && d <= hi) p->alive = false;
    }
  }
}

// ── damage plumbing ──────────────────────────────────────────────────────────

// Turns whatever a hit just cut loose into wreckage. Chunks are cut from the
// parent's artwork only when they are big enough or near enough to be seen;
// the rest is demoted to particles, because each debris body costs a texture.
static void spill_chunks(hf_battle *b, SDL_Renderer *ren, hf_ship *ship, const hf_hit_result *hit, float dirx,
                         float diry, bool is_player) {
  for (int c = 0; c < hit->n_chunks; c++) {
    const hf_chunk *ch = &hit->chunks[c];
    const float dx = ship->x - b->player.x, dy = ship->y - b->player.y;
    const float dist2 = dx * dx + dy * dy;
    const bool worth_a_body = ch->n_mods >= HF_DEBRIS_MIN_MODS || dist2 < HF_DEBRIS_NEAR * HF_DEBRIS_NEAR;

    const float cx = ship->x + ch->local_x * cosf(ship->rot) - ch->local_y * sinf(ship->rot);
    const float cy = ship->y + ch->local_x * sinf(ship->rot) + ch->local_y * cosf(ship->rot);

    // Whether a piece is worth a body of its own is decided by its size and how
    // close the player is to it, not by whose hull it came off. It used to be
    // gated on !is_player as well, and nothing said why — the effect was that an
    // enemy shed tumbling sections while the player's own ship, including in the
    // second it comes apart, shed only smoke. That is the one destruction in the
    // game the player is certainly looking at.
    if (worth_a_body) {
      // Through the section spawner and not the chunk spawner: a limb large
      // enough to be half a ship is cut into slabs first, so what leaves a kill
      // is wreckage rather than a piece of warship under way. See
      // hf_debris_spawn_section.
      const int made = hf_debris_spawn_section(&b->debris, ren, &b->fx, ship, ch, dirx, diry, &b->fx_rng);
      if (made > 0) {
        b->chunks_detached++;
        hf_snd_play_at(HF_SND_SECTION_TORN, cx, cy, b->player.x, b->player.y);
      }
    } else {
      hf_fx_smoke(&b->fx, &b->fx_rng, cx, cy, 2 + ch->n_mods / 2, 18.0f, (float)ch->n_mods * 0.5f + 3.0f);
      hf_fx_sparks(&b->fx, &b->fx_rng, cx, cy, dirx, diry, 6 + ch->n_mods, 120.0f, hf_rgba(255, 190, 130, 220));
    }
  }
  if (hit->n_chunks > 0) hf_ship_remove_chunks(ship, ren, hit);
}

// What a hit knocked off a hull that is still a hull.
//
// `spill_chunks` above answers the section that came loose; this answers the
// plate, the gun or the bunker that died where it stood. Both matter and they
// are not the same event: a section leaves as one heavy body, a module leaves
// as a chip of the ship's own artwork, and the hole it leaves behind is what
// the player reads as damage. Until this existed, a hull under sustained fire
// was erased plate by plate with nothing flying and nothing to look at.
//
// Every flake gets sparks on the wound. Only the ones big enough to be a shape
// on screen get a body, and only for hulls near enough to the player to be
// looked at — the readback that cuts a piece is the expensive half of this, and
// a fight thirty screens away does not need it.
#define HF_FLAKE_BODIES 6
#define HF_FLAKE_NEAR 1200.0f

static void spill_flakes(hf_battle *b, SDL_Renderer *ren, hf_ship *ship, const hf_hit_result *hit, float dirx,
                         float diry) {
  if (hit->n_flakes <= 0 || !ship->design) return;
  const bool living = ship->design->material == HF_MAT_FLESH;
  const float cr = cosf(ship->rot), sr = sinf(ship->rot);

  for (int i = 0; i < hit->n_flakes; i++) {
    const hf_flake *f = &hit->flakes[i];
    const float ox = f->local_x * cr - f->local_y * sr;
    const float oy = f->local_x * sr + f->local_y * cr;
    const float len = sqrtf(ox * ox + oy * oy) + 1e-3f;
    // Outward from the hull's own centre, so a wound on the far side sprays
    // away from the ship instead of into its middle.
    const float nx = ox / len, ny = oy / len;
    const float px = ship->x + ox, py = ship->y + oy;

    // Spark count from the size of what was knocked out: a bunker going throws
    // more than a vent, and the player can read how bad that hit was from the
    // spray alone.
    int n = 4 + (int)f->pw * (int)f->ph / 240;
    if (n > 14) n = 14;
    if (living) {
      hf_fx_blood(&b->fx, &b->fx_rng, px, py, nx, ny, n, 170.0f, true);
    } else {
      hf_fx_sparks(&b->fx, &b->fx_rng, px, py, nx, ny, n, 210.0f, hf_rgba(255, 216, 152, 245));
      // A little comes back the other way: the round that did it went in, and
      // what it hit comes out of the hole it made.
      hf_fx_sparks(&b->fx, &b->fx_rng, px, py, -nx, -ny, 3, 95.0f, hf_rgba(255, 148, 66, 215));
    }
  }

  const float dx = ship->x - b->player.x, dy = ship->y - b->player.y;
  if (dx * dx + dy * dy > HF_FLAKE_NEAR * HF_FLAKE_NEAR) return;

  const int made = hf_debris_spawn_flakes(&b->debris, ren, &b->fx, ship, hit->flakes, hit->n_flakes, dirx, diry,
                                          HF_FLAKE_BODIES, &b->fx_rng);
  if (made > 0) {
    b->plates_knocked += (uint64_t)made;
    if (b->tick % 4 == 0) hf_snd_play_at(HF_SND_SECTION_TORN, ship->x, ship->y, b->player.x, b->player.y);
  }
}

// What a round is worth against heavy plate. The projectile kind is the round
// type the weapon table already chose, so nothing has to be threaded through
// the firing code: a slug defeats plate, a shell does not care about it, and a
// bullet is what bounces.
static uint8_t pen_for_projectile(uint8_t kind) {
  switch (kind) {
    case HF_PROJ_SLUG: return HF_PEN_KINETIC;
    case HF_PROJ_SHELL:
    case HF_PROJ_MISSILE: return HF_PEN_HEAVY;
    case HF_PROJ_BOLT: return HF_PEN_ENERGY;
    default: return HF_PEN_LIGHT;
  }
}

// A sustained cutter is not a round: it does not skate off a plate the way a
// single impact does, so the beam weapons count as kinetic.
static uint8_t pen_for_weapon(uint8_t id) {
  switch (id) {
    case HF_WPN_BEAM:
    case HF_WPN_EV_CUTTER:
    case HF_WPN_ARC:
    case HF_WPN_EV_CROWN: return HF_PEN_KINETIC;
    // A bolt of light, and the only thing in the table that carries this: it is
    // neither turned nor ricocheted, and it sets alight what it touches.
    case HF_WPN_BLASTER: return HF_PEN_ENERGY;
    default: return HF_PEN_LIGHT;
  }
}

// A point-defence mount, named by role rather than by a flag on the weapon
// table: the PD laser and the interceptor grid it evolves into are the two guns
// whose job is what is coming at the ship rather than what is in front of it,
// and the priority they fire in is the whole difference. Everything else with an
// omni mount keeps the plain "closest thing" behaviour it always had.
static bool is_point_defence(uint8_t id) {
  return id == HF_WPN_PD_LASER || id == HF_WPN_EV_INTERCEPTOR;
}

// The anti-air gun, named by role for the same reason: the flak burst and the
// storm it evolves into are the two mounts whose target is not what the player
// is pointing at. A crosshair is a scarce thing in a fight, and the aircraft a
// carrier puts in the air is small, fast, and not worth spending it on — so the
// flak picks its own, and it is the one weapon allowed to.
static bool is_flak(uint8_t id) {
  return id == HF_WPN_FLAK || id == HF_WPN_EV_STORM;
}

// The bang when a hull's last core goes, and the shove that throws the
// wreckage clear. Shared by the ordinary death and by a hull that came apart
// on its own, because those two look identical from the outside and should.
static void ship_destroyed_effects(hf_battle *b, hf_ship *ship, bool is_player) {
  const bool living = ship->design && ship->design->material == HF_MAT_FLESH;
  // How big the explosion is, as a fraction of a capital's.
  //
  // The old figure was linear in the hull's length, 26 + 0.18 * length, so a
  // fighter's death was 32 units across and a capital's 58 — under two to one,
  // when the hulls themselves run five to one (34 units to 180, see SIZES in
  // ship.c). Every death in the game therefore looked like the same event at
  // slightly different sizes, which is the thing the reference does not do: a
  // capital going up there fills the frame and a fighter going up is a puff.
  //
  // Squared, so the difference is visible without a fighter's death becoming an
  // event: 25 units for a fighter, 150 for a capital. The reference's own
  // fireball reaches 72% of the frame width, and ours deliberately does not —
  // hulkfall puts several times as many ships on the field at several times the
  // speed, and a frame-wide flash on each of them is a white screen. See
  // docs/reference.md §3 for the measurement and this paragraph for the
  // disagreement with it.
  const float t = ship->design ? ship->design->length / 180.0f : 0.5f;
  // Cubed rather than squared, and the reason is the user's note that the
  // explosions still do not look like the reference: at the square, a capital
  // dying threw a fireball 380 units across on a 1600-unit frame — a quarter of
  // the width, where the reference's fills more than half of it. The cubic
  // keeps a fighter's death exactly as small as it was (20 units, a puff) and
  // makes a capital's four times that, which is the difference between every
  // death in the game looking like the same event and the size of what died
  // being the thing you notice. The physical front is unchanged: this radius is
  // what is drawn and what casts light, not what shoves wreckage.
  // 240 for the player, and that is the reference's own number rather than a
  // taste: measured off a staged frame, a 190-unit blast is 4.5 hull lengths
  // across and theirs is 6, and 240 lands ours on theirs (measured at four ages:
  // 1.31 spread of bright area, still well inside the rule the shape check
  // enforces). The enemy branch is the same correction through the cube it
  // already had.
  const float blast = is_player ? 240.0f : 18.0f + 300.0f * t * t * t;
  // The number of pieces an explosion throws scales with the hull too, and it
  // did not: every enemy in the game passed `strength = 2`, so a fighter and a
  // dreadnought both came apart into six fragments and eight embers and only
  // the fireball's size differed. The user asked for the flash to follow the
  // size of what died, and half of "size" is how much stuff comes off it.
  //
  // Two at a fighter, eight at a capital, off the same fraction of a capital
  // that the radius uses, so the two cannot drift apart.
  const int strength = is_player ? 5 : 2 + (int)(t * 6.0f + 0.5f);
  hf_fx_blast(&b->fx, &b->fx_rng, ship->x, ship->y, blast, strength);

  // And it throws the wreckage that is already lying around, at the same radius
  // the fireball has. This is the difference between a hull that explodes among
  // its own sections and one that explodes in an empty patch of sky: the pieces
  // it shed on the way down are still there, and the blast is what scatters
  // them. A wreck is a heap; an explosion is what turns it into a field.
  hf_debris_blast(&b->debris, ship->x, ship->y, blast * 1.4f, 60.0f + blast * 0.9f);
  if (living) {
    // A corpse rather than a fireball: a great burst of blood and tissue
    // outward from where the thing was, and a little of it still glowing.
    for (int k = 0; k < 26; k++) {
      const float a = hf_rng_range(&b->fx_rng, 0.0f, 6.2831853f);
      hf_fx_blood(&b->fx, &b->fx_rng, ship->x, ship->y, cosf(a), sinf(a), 3, blast * 2.6f, false);
    }
    hf_fx_blood(&b->fx, &b->fx_rng, ship->x, ship->y, 0.0f, -1.0f, 14, blast * 1.4f, true);
  }
  hf_snd_play_at(is_player ? HF_SND_EXPLOSION_BIG : (ship->design->size >= HF_SIZE_CRUISER ? HF_SND_EXPLOSION_BIG
                                                                                          : HF_SND_EXPLOSION_SMALL),
                 ship->x, ship->y, b->player.x, b->player.y);
  // Nearby wreckage is thrown outward by the blast, which is most of what
  // makes a kill feel like it had weight.
  for (int i = 0; i < HF_DEBRIS_MAX; i++) {
    hf_debris *db = &b->debris.items[i];
    if (!db->alive) continue;
    const float dx = db->x - ship->x, dy = db->y - ship->y;
    const float d2 = dx * dx + dy * dy;
    if (d2 > blast * blast * 9.0f || d2 < 1.0f) continue;
    const float d = sqrtf(d2);
    const float kick = 220.0f / (1.0f + d * 0.02f);
    db->vx += dx / d * kick;
    db->vy += dy / d * kick;
    db->ang_vel += hf_rng_spread(&b->fx_rng, 3.0f);
  }
  b->shake = fmaxf(b->shake, is_player ? 1.0f : 0.55f);
  if (is_player) b->flash = 0.9f;
}

// Experience, and what a level is worth. Defined here rather than beside the
// loot it used to come from because the damage path — the one that pays it now —
// is above.
static void gain_xp(hf_battle *b, float amount);

// Applies damage at a world point and handles every consequence: sparks, the
// chunks it cut loose, and the explosion if it was the last thing holding the
// ship together.
//
// `pen` says how well the round defeats heavy plate; a ricochet comes back in
// the result, and the caller that owns the projectile is the one that turns it
// around.
static bool apply_hit(hf_battle *b, SDL_Renderer *ren, hf_ship *ship, bool is_player, float wx, float wy, float amount,
                      float dirx, float diry, uint8_t pen, float reach, hf_hit_result *out) {
  if (out) {
    memset(out, 0, sizeof *out);
    out->primary_mod = -1;
  }
  if (ship->destroyed) return false;
  if (!hf_ship_hit_test(ship, wx, wy, reach)) return false;

  // Hardened Subsystems shaves a flat fraction off everything the player
  // takes, after shields and armour have had their turn.
  if (is_player && b->stats.damage_resist > 0.0f) amount *= (1.0f - b->stats.damage_resist);

  hf_hit_result hit = hf_ship_damage(ship, ren, wx, wy, amount, dirx, diry, &b->rng, pen);
  if (!hit.any_damage) return false;

  // Experience comes from fighting.
  //
  // It used to come from the salvage a wreck shed, which meant the run was paid
  // for *killing* and for nothing else: a ship whose guns were too light to
  // finish anything could chew a hull down to its last plate, learn nothing, and
  // never see a card. Now every point of damage the player does is a point of
  // experience — the crew learns by fighting, and a gun that bites but does not
  // kill still teaches them something. The salvage itself is still dropped and
  // still collected; it is scrap for the carrier now rather than a level.
  if (!is_player) gain_xp(b, hit.damage_done * HF_XP_PER_DAMAGE);

  b->mods_destroyed += (uint64_t)hit.mods_destroyed;

  // A bolt of light sets alight what it touches.
  //
  // This is the destruction model's new condition, and it is the reason the
  // blaster is a different weapon rather than a faster bullet. A kinetic round
  // is finished when it stops: it has spent itself on a plate and the damage is
  // over. A bolt is not — it arrives, it burns through, and the module it
  // touched keeps burning afterwards, which is a thing the *ship* now has to
  // deal with rather than a number that was subtracted from it. A fight between
  // two ships armed with bolts is therefore a fight about heat and time, and one
  // between a bolt and a gun is a fight about who can afford to be patient.
  //
  // Ignition is not a particle effect here: `burn` is a state of the hull that
  // spreads, damages, and is drawn, and it has been in the model since the
  // elemental rounds landed.
  // Not every bolt: a fire per hit meant a burning hull per hit, and the field
  // fills with them — the cost is in the fire simulation and in the particles,
  // and the player's report was that the game got slower. A bolt lights what it
  // hits when it hits it *properly*, which is the same rule the incendiary mod
  // uses and the same rule a fire needs to be worth watching.
  if (pen == HF_PEN_ENERGY && hit.damage_done >= 7.0f) hf_ship_ignite_at(ship, wx, wy, 0.5f);

  // What a hit throws depends on what it hit. This is the whole reason the
  // material is a property of the hull rather than a palette swap: the same
  // damage model produces sparks and burning plating on a built ship, and
  // blood and torn tissue on a grown one.
  const bool living = ship->design && ship->design->material == HF_MAT_FLESH;

  // A module coming apart is its own event, in its own place. This is what
  // makes a hull under sustained fire look like it is being chewed apart
  // rather than merely losing hit points.
  if (hit.mods_destroyed > 0 && hit.primary_mod >= 0) {
    const float radius = module_blast_radius(hit.primary_kind);
    hf_fx_mini_blast(&b->fx, &b->fx_rng, hit.primary_x, hit.primary_y, radius, living);
    // A reactor or a fuel bunker going off is not just a bigger puff: it
    // shoves whatever is next to it.
    if (hit.primary_kind == HF_CELL_REACTOR || hit.primary_kind == HF_CELL_FUEL) {
      hf_battle_raise_shockwave(b, hit.primary_x, hit.primary_y,
                      hit.primary_kind == HF_CELL_REACTOR ? 130.0f : 90.0f, 18.0f, living);
    }
  }

  // A deflection is not an impact, and drawing it as one is how a player ends
  // up thinking their gun is broken. Pale, fast, thrown *along* the new
  // direction: the round skated off, and the spray says which way.
  if (hit.stopped == HF_STOP_RICOCHET) {
    hf_fx_sparks(&b->fx, &b->fx_rng, wx, wy, hit.refl_x, hit.refl_y, 18, 300.0f, hf_rgba(198, 230, 255, 245));
    hf_fx_sparks(&b->fx, &b->fx_rng, wx, wy, -hit.refl_x, -hit.refl_y, 5, 110.0f, hf_rgba(255, 200, 130, 210));
    if (b->tick % 3 == 0) hf_snd_play_at(HF_SND_SHIELD_HIT, wx, wy, b->player.x, b->player.y);
  } else {
    // A round that stops dead in the plate is loud too: the feedback that
    // matters is "that did nothing", not silence.
    if (hit.stopped == HF_STOP_PLATE) {
      hf_fx_sparks(&b->fx, &b->fx_rng, wx, wy, dirx, diry, 12, 170.0f, hf_rgba(255, 226, 190, 235));
      hf_fx_sparks(&b->fx, &b->fx_rng, wx, wy, -dirx, -diry, 6, 80.0f, hf_rgba(255, 168, 88, 210));
    }
    hf_hit_effects(&b->fx, &b->fx_rng, living, ship->shield > 0.0f, hit.mods_destroyed > 0, wx, wy, dirx, diry);
    // Rate limited: a beam that damages on every tick would otherwise turn
    // into a solid drone instead of a sound.
    if (b->tick % 3 == 0) {
      // A round landing on a living hull is a different noise, and the
      // difference is most of what tells a player which level they are in
      // without looking at the HUD.
      hf_snd_play_at(ship->shield > 0.0f ? HF_SND_SHIELD_HIT : (living ? HF_SND_IMPACT_FLESH : HF_SND_IMPACT), wx, wy,
                     b->player.x, b->player.y);
    }
  }

  // Anything that went off inside the hull, in its own place. A magazine chain
  // is several of these, and the point of them is that they are spread across
  // the ship rather than piled on the aim point.
  for (int i = 0; i < hit.n_detonations; i++) {
    const hf_detonation *det = &hit.detonations[i];
    hf_fx_blast(&b->fx, &b->fx_rng, det->x, det->y, det->r, 3);
    // The blast front is what takes the section with it: it shoves hulls off
    // their line and sweeps incoming fire out of the air.
    hf_battle_raise_shockwave(b, det->x, det->y, det->r * 1.9f, 14.0f, living);
    b->shake = fmaxf(b->shake, 0.6f);
  }

  if (hit.stopped == HF_STOP_RICOCHET) b->ricochets++;
  if (hit.stopped == HF_STOP_PLATE) b->non_penned++;

  // A plate that has just gone critical is worth warning about before it goes:
  // the smoke is what tells the player which module is about to stop being a
  // module.
  if (hit.mods_critical > 0 && hit.primary_mod >= 0) {
    hf_fx_smoke(&b->fx, &b->fx_rng, hit.primary_x, hit.primary_y, 2, 8.0f, ship->design->cell * 0.9f);
    b->mods_critical += (uint64_t)hit.mods_critical;
  }

  if (hit.fuse_lit) {
    hf_snd_play_at(HF_SND_SECTION_TORN, ship->x, ship->y, b->player.x, b->player.y);
    hf_fx_mini_blast(&b->fx, &b->fx_rng, ship->x, ship->y, ship->design->length * 0.35f, living);
    b->shake = fmaxf(b->shake, is_player ? 1.0f : 0.45f);
  }

  spill_chunks(b, ren, ship, &hit, dirx, diry, is_player);
  spill_flakes(b, ren, ship, &hit, dirx, diry);

  if (hit.core_lost) ship_destroyed_effects(b, ship, is_player);
  if (out) *out = hit;
  return true;
}

// A hull that is on fire, and the second it finishes coming apart. Called once
// per tick for every ship, which is why the first thing it does is nothing at
// all for a hull that is undamaged.
static void tick_ship_damage(hf_battle *b, SDL_Renderer *ren, hf_ship *ship, bool is_player, float dt) {
  if (!ship->design || ship->destroyed) return;
  // A hull that is on fire is ticked even when nothing is hitting it: the fire
  // is doing damage of its own, and it is the only thing in the game that can
  // kill a ship nobody is shooting at.
  if (ship->burn <= 0.0f && ship->fuse <= 0.0f && ship->n_fires == 0 && !ship->dirty) return;

  // The FX stream, not the battle's. A fire's smoke used to be drawn from the
  // battle's RNG, which meant the number of smoke puffs a burning hull happened
  // to emit shifted every later decision in the run — the one thing the whole
  // determinism contract says cosmetics must never do.
  hf_hit_result hit = hf_ship_tick(ship, ren, &b->fx, &b->fx_rng, dt);

  if (hit.fuse_lit) {
    // The structure just went. Nothing has come off yet: this is the warning,
    // and it has to be impossible to miss, because the ship is about to become
    // a hazard to be near rather than a target to shoot.
    const bool living = ship->design->material == HF_MAT_FLESH;
    hf_snd_play_at(HF_SND_SECTION_TORN, ship->x, ship->y, b->player.x, b->player.y);
    hf_fx_mini_blast(&b->fx, &b->fx_rng, ship->x, ship->y, ship->design->length * 0.35f, living);
    for (int k = 0; k < 10; k++) {
      const float ox = hf_rng_spread(&b->fx_rng, ship->design->length * 0.4f);
      const float oy = hf_rng_spread(&b->fx_rng, ship->design->length * 0.4f);
      hf_fx_smoke(&b->fx, &b->fx_rng, ship->x + ox, ship->y + oy, 1, 16.0f, 5.0f);
    }
    b->shake = fmaxf(b->shake, is_player ? 1.0f : 0.45f);
  }

  if (hit.mods_destroyed > 0) b->mods_destroyed += (uint64_t)hit.mods_destroyed;
  if (hit.n_chunks > 0) spill_chunks(b, ren, ship, &hit, 0.0f, 0.0f, is_player);
  if (hit.core_lost) ship_destroyed_effects(b, ship, is_player);

  for (int i = 0; i < hit.n_detonations; i++) {
    const hf_detonation *det = &hit.detonations[i];
    hf_fx_blast(&b->fx, &b->fx_rng, det->x, det->y, det->r, 3);
    // A magazine or a reactor going off is the biggest thing that happens to a
    // wreck: it is what throws the sections apart instead of leaving them in a
    // clump where the hull used to be. The visible blast is the same radius the
    // push uses, so what the player sees going off is what moved the pieces.
    hf_debris_blast(&b->debris, det->x, det->y, det->r * 1.8f, 150.0f + det->r * 1.4f);
    b->shake = fmaxf(b->shake, 0.5f);
  }
}

// Everything the blast touches, on top of whatever it hit directly.
static void apply_blast(hf_battle *b, SDL_Renderer *ren, float x, float y, float radius, float damage,
                        bool against_player) {
  hf_fx_blast(&b->fx, &b->fx_rng, x, y, radius, 1);

  // Strike craft are caught by a blast like anything else, and only by the side
  // that did not fire it: a mortar bursting in the middle of a dogfight is how
  // a player clears a wing without a point-defence mount, and it would be
  // nonsense if it also cleared their own.
  {
    const hf_strike_ctx sc = strike_ctx(b);
    hf_strike_blast(&b->strikes, &sc, !against_player, x, y, radius, damage);
  }

  if (against_player) {
    const float dx = b->player.x - x, dy = b->player.y - y;
    if (dx * dx + dy * dy < radius * radius) {
      const float d = sqrtf(dx * dx + dy * dy) + 1e-3f;
      apply_hit(b, ren, &b->player, true, b->player.x, b->player.y, damage, dx / d, dy / d, HF_PEN_HEAVY, HF_HIT_REACH,
              NULL);
    }
    return;
  }

  const int n = hf_spatial_query(&b->hash, x, y, radius + 120.0f, b->query_buf, b->query_cap);
  for (int i = 0; i < n; i++) {
    hf_enemy *e = &b->enemies.items[b->query_buf[i]];
    if (!e->alive || e->ship.destroyed) continue;
    const float dx = e->ship.x - x, dy = e->ship.y - y;
    const float d2 = dx * dx + dy * dy;
    if (d2 > radius * radius) continue;
    const float d = sqrtf(d2) + 1e-3f;
    // Falls off with distance, so a near miss is a near miss.
    apply_hit(b, ren, &e->ship, false, e->ship.x, e->ship.y, damage * (1.0f - 0.5f * d / radius), dx / d, dy / d,
              HF_PEN_HEAVY, HF_HIT_REACH, NULL);
  }
}

// ── weapon resolution for the guns that are not projectiles ─────────────────

static void spawn_shotfx(hf_battle *b, uint8_t kind, float x0, float y0, float x1, float y1, float life, float width,
                         SDL_FColor color) {
  hf_shotfx *f = &b->shotfx[b->shotfx_cursor];
  b->shotfx_cursor = (b->shotfx_cursor + 1) % HF_SHOTFX_MAX;
  f->alive = true;
  f->x0 = x0;
  f->y0 = y0;
  f->x1 = x1;
  f->y1 = y1;
  f->life_max = f->life = life;
  f->width = width;
  f->kind = kind;
  f->color = color;
}

// Bench hook: HF_DBG_BEAM=1 prints every hull a traced beam's walk met and where
// the walk stopped. It exists because a beam can be wrong in a way that leaves no
// trace in the game — a beam that stops one hull too late looks exactly like a
// beam that hit, and the only way to see the difference is to read the line.
// Cached, because this is asked once per hit on the damage path.
static bool dbg_beam_on(void) {
  static int on = -1;
  if (on < 0) on = getenv("HF_DBG_BEAM") ? 1 : 0;
  return on == 1;
}

// A beam is traced rather than simulated: the damage lands on the tick it is
// fired, and what is left behind is only the light. Simulating a segment that
// lives for a third of a second would mean tracking what it already hit, and
// a cutter that hits the same hull sixty times a second is not a weapon, it is
// a bug with a nice particle effect.
static void resolve_hitscan(hf_battle *b, SDL_Renderer *ren, hf_weapon *w, float tx, float ty) {
  const hf_weapon_def *def = &HF_WEAPONS[w->id];
  float mx, my;
  hf_weapon_muzzle(w, &b->player, &mx, &my);

  const float ang = atan2f(ty - my, tx - mx);
  const float ux = cosf(ang), uy = sinf(ang);
  const float reach = def->range;
  const float half_width = def->mode_param;
  const float damage = hf_weapon_damage(w) * b->stats.damage_mul;

  int hit[64];
  int n_hit = 0;
  float end_x = mx + ux * reach, end_y = my + uy * reach;

  // Walk the line, and stop at the first thing solid enough to block it. Only
  // the superweapons see through a hull — the cutting lance is the one laser in
  // the game that does — and for everything else the beam ends on the ship it
  // hit, both for the damage and for the light. A beam traced to its full range
  // and drawn there while the hull it just cut sits halfway along it is a
  // picture of a weapon that missed.
  const bool through = def->pierces_hulls;
  bool stopped = false;
  const float step = 14.0f;
  if (dbg_beam_on()) {
    printf("  beam: %s muzzle (%.0f,%.0f) ang %.3f reach %.0f half %.1f through %d\n", def->name, mx, my, ang, reach,
           half_width, (int)through);
  }
  for (float travelled = 0.0f; travelled <= reach && !stopped; travelled += step) {
    const float px = mx + ux * travelled;
    const float py = my + uy * travelled;
    const int n = hf_spatial_query(&b->hash, px, py, half_width + 90.0f, b->query_buf, b->query_cap);
    for (int k = 0; k < n; k++) {
      const int idx = b->query_buf[k];
      hf_enemy *e = &b->enemies.items[idx];
      if (!e->alive || e->ship.destroyed) continue;
      if (!hf_ship_hit_test(&e->ship, px, py, half_width)) continue;
      bool seen = false;
      for (int h = 0; h < n_hit; h++) {
        if (hit[h] == idx) {
          seen = true;
          break;
        }
      }
      if (seen) continue;
      if (n_hit < 64) hit[n_hit++] = idx;

      const bool landed =
          apply_hit(b, ren, &e->ship, false, px, py, damage, ux, uy, pen_for_weapon(w->id), half_width, NULL);
      if (dbg_beam_on()) {
        printf("  beam: hit enemy %d at travel %.0f (%.0f,%.0f) landed %d\n", idx, travelled, px, py, (int)landed);
      }
      if (def->blast > 0.0f) apply_blast(b, ren, px, py, def->blast, damage * 0.6f, false);
      if (landed && !through) {
        end_x = px;
        end_y = py;
        stopped = true;
        break;
      }
    }
  }

  spawn_shotfx(b, HF_SHOTFX_BEAM, mx, my, end_x, end_y, 0.13f, 3.0f,
               hf_rgb(def->rgb[0], def->rgb[1], def->rgb[2]));
}

// Lightning that jumps. Each jump reaches a little less far than the last, so
// a chain into a crowd is a chain and a chain into open space is one hit.
static void resolve_chain(hf_battle *b, SDL_Renderer *ren, hf_weapon *w, int first, float tx, float ty) {
  const hf_weapon_def *def = &HF_WEAPONS[w->id];
  float mx, my;
  hf_weapon_muzzle(w, &b->player, &mx, &my);

  const float damage = hf_weapon_damage(w) * b->stats.damage_mul;
  const int max_jumps = 1 + (int)def->mode_param;

  int used[64];
  int n_used = 0;
  int cur = first;
  float from_x = mx, from_y = my;

  for (int jump = 0; jump < max_jumps && cur >= 0; jump++) {
    hf_enemy *e = &b->enemies.items[cur];
    if (!e->alive || e->ship.destroyed) break;

    const float to_x = e->ship.x, to_y = e->ship.y;
    float dx = to_x - from_x, dy = to_y - from_y;
    const float d = sqrtf(dx * dx + dy * dy) + 1e-3f;
    apply_hit(b, ren, &e->ship, false, to_x, to_y, damage * (1.0f - 0.12f * (float)jump), dx / d, dy / d,
              HF_PEN_KINETIC, HF_HIT_REACH, NULL);

    spawn_shotfx(b, HF_SHOTFX_ARC, from_x, from_y, to_x, to_y, 0.16f, 2.0f,
                 hf_rgb(def->rgb[0], def->rgb[1], def->rgb[2]));

    if (n_used < 64) used[n_used++] = cur;
    from_x = to_x;
    from_y = to_y;

    // Next jump: the nearest hull not already struck, and closer than the
    // previous jump was, so the arc visibly loses energy.
    int next = -1;
    float best = d * 1.15f;
    const int n = hf_spatial_query(&b->hash, from_x, from_y, 320.0f, b->query_buf, b->query_cap);
    for (int k = 0; k < n; k++) {
      const int idx = b->query_buf[k];
      const hf_enemy *cand = &b->enemies.items[idx];
      if (!cand->alive || cand->ship.destroyed) continue;
      bool seen = false;
      for (int u = 0; u < n_used; u++) {
        if (used[u] == idx) {
          seen = true;
          break;
        }
      }
      if (seen) continue;
      const float cdx = cand->ship.x - from_x, cdy = cand->ship.y - from_y;
      const float cd = sqrtf(cdx * cdx + cdy * cdy);
      if (cd < best) {
        best = cd;
        next = idx;
      }
    }
    cur = next;
    (void)tx;
    (void)ty;
  }
}

// ── drones ───────────────────────────────────────────────────────────────────

// An escort is not a projectile: it exists between shots, orbits on its own,
// and outlives any single target. Two per copy of the weapon, capped.
static void ensure_drones(hf_battle *b, const hf_weapon *w) {
  const int want = (w->level >= 4 ? 4 : (w->level >= 2 ? 3 : 2));
  while (b->n_drones < want && b->n_drones < HF_DRONE_MAX) {
    hf_drone *d = &b->drones[b->n_drones];
    memset(d, 0, sizeof *d);
    d->alive = true;
    d->angle = 6.2831853f * (float)b->n_drones / (float)want;
    d->radius = 78.0f + 7.0f * (float)(b->n_drones % 2);
    d->speed = 1.15f + 0.09f * (float)(b->n_drones % 3);
    d->cd = hf_rng_range(&b->rng, 0.1f, 0.7f);
    b->n_drones++;
  }
}

static void tick_drones(hf_battle *b, SDL_Renderer *ren, float dt) {
  if (b->n_drones <= 0) return;

  // Find the drone bay's current level, if the player still has one. Losing the
  // weapon has to lose the escorts with it.
  const hf_weapon *bay = NULL;
  for (int i = 0; i < b->n_weapons; i++) {
    if (b->weapons[i].id == HF_WPN_DRONES) {
      bay = &b->weapons[i];
      break;
    }
  }
  if (!bay) {
    b->n_drones = 0;
    return;
  }

  const hf_weapon_def *def = &HF_WEAPONS[bay->id];
  const float damage = hf_weapon_damage(bay) * b->stats.damage_mul;

  for (int i = 0; i < b->n_drones; i++) {
    hf_drone *d = &b->drones[i];
    if (!d->alive) continue;

    d->angle += d->speed * dt;
    const float x = b->player.x + cosf(d->angle) * d->radius;
    const float y = b->player.y + sinf(d->angle) * d->radius;

    d->cd -= dt;
    if (d->cd > 0.0f) continue;

    const int near = hf_battle_nearest_enemy(b, x, y, def->range);
    if (near < 0) continue;
    const hf_ship *t = &b->enemies.items[near].ship;

    d->cd = hf_weapon_cooldown(bay) * 1.6f;
    float ang = atan2f(t->y - y, t->x - x);
    ang += hf_rng_spread(&b->rng, def->spread_rad);
    hf_proj proto;
    memset(&proto, 0, sizeof proto);
    proto.x = x;
    proto.y = y;
    proto.vx = cosf(ang) * def->speed;
    proto.vy = sinf(ang) * def->speed;
    proto.life = def->life;
    proto.damage = damage;
    proto.radius = def->radius;
    proto.kind = HF_PROJ_BULLET;
    proto.from_player = 1;
    proto.target = -1;
    proto.color = hf_rgb(def->rgb[0], def->rgb[1], def->rgb[2]);
    hf_proj_spawn(&b->shots, &proto);
  }
}

// Defined with the rest of the progression code below; the chest screen needs
// both the moment it applies an item.
static void apply_stats(hf_battle *b);

// ── the chest screen ─────────────────────────────────────────────────────────

// Seconds each item takes to resolve: a stretch of flickering names, then the
// lock. Long enough to be a moment, short enough that a three-roll chest does
// not become a cutscene.
#define HF_CHEST_ITEM_TIME 0.95f
#define HF_CHEST_SPIN_TIME 0.62f

// Applies one item. Kept apart from the reveal so that the reveal can run at
// its own pace without caring what the items do.
// A new weapon is not put anywhere by the game: the player chooses the mount,
// and the world stops while they do.
//
// Both ways in come through here — a level-up card and a chest — because a
// weapon that arrives by a different route must not arrive by a different rule.
// It did. The chest asked which mount when the fit had room to spare, and only
// when there was room to spare; the card took the next free mount without
// asking at all, and once the six mounts were full it threw the card away and
// said nothing. That is the "module selection does not work" report, and it was
// two different implementations of one decision.
static void offer_weapon(hf_battle *b, hf_weapon_id id) {
  b->pending_weapon = (uint8_t)id;
  b->pending_mod = HF_WMOD_COUNT;
  b->open_choosing = true;
  b->mounts_offered++;
}

// An elemental mod needs a gun the same way a weapon needs a mount, and the
// answer is the same screen: the fit is on it, with the levels of the mod in
// question on every gun, and the player points at the one they mean.
//
// This is what "upgrades that go on a specific weapon of my choosing" means in
// practice. A mod applied to the whole fit is a stat; applied to one gun it is a
// decision, and the two guns the player is choosing between are usually not
// alike — a rotary that has already spun up, a main gun that fires once a
// second, a flak mount that is there for the aircraft.
static void offer_mod(hf_battle *b, uint8_t mod) {
  b->pending_mod = mod;
  b->pending_weapon = HF_WPN_COUNT;
  b->open_choosing = true;
  b->mounts_offered++;
}

static void apply_chest_item(hf_battle *b, const hf_card *c) {
  switch (c->kind) {
    case HF_CARD_WEAPON_NEW:
      // Which mount is half of what the weapon does, so the player picks it —
      // whether the fit is empty, has room to spare, or is full and something
      // has to be given up. See offer_weapon.
      offer_weapon(b, (hf_weapon_id)c->id);
      break;
    case HF_CARD_WEAPON_UP:
      for (int i = 0; i < b->n_weapons; i++) {
        if (b->weapons[i].id != c->id) continue;
        if (b->weapons[i].level < HF_WEAPON_MAX_LEVEL) b->weapons[i].level++;
        break;
      }
      break;
    case HF_CARD_WEAPON_MOD:
      // Chests roll weapons and passives and do not hand out mods, but the
      // switch is total on purpose: a mod card that reached this path would
      // otherwise fall into the default and increment a *passive* by a mod id.
      offer_mod(b, c->id);
      break;
    case HF_CARD_PASSIVE:
    default:
      if (b->passives[c->id] < HF_PASSIVES[c->id].max_level) b->passives[c->id]++;
      hf_stats_recompute(&b->stats, b->passives);
      apply_stats(b);
      break;
  }
}

// Installs the pending weapon in the mount the player picked.
//
// An occupied mount is *replaced*, and what was in it is gone. It used to be
// shuffled to the end of the fit instead, which was fine while the fit was
// three weapons and meaningless once it was six: with every mount full there is
// no end to shuffle to, and a fit that silently rearranges itself is a fit the
// player cannot plan a build around. Empty mounts take the weapon and the fit
// grows.
static void place_pending_weapon(hf_battle *b, int slot) {
  if (slot < 0) slot = 0;
  const int cap = b->mount_cap > 0 ? b->mount_cap : HF_WEAPON_SLOTS;
  if (slot > cap - 1) slot = cap - 1;
  // A mount past the end of the fit is not a hole to leave: the fit is a list,
  // and the weapon goes in the next free mount instead. That is what a player
  // clicking the fourth row of a three-gun fit means.
  if (slot >= b->n_weapons) slot = b->n_weapons < cap ? b->n_weapons : cap - 1;

  if (slot < b->n_weapons) b->mounts_replaced++;
  hf_weapon_init(&b->weapons[slot], (hf_weapon_id)b->pending_weapon);
  if (slot >= b->n_weapons) b->n_weapons = slot + 1;
  if (b->weapons[slot].id == HF_WPN_DRONES) ensure_drones(b, &b->weapons[slot]);
  hf_battle_rebind_mounts(b);
  b->pending_weapon = HF_WPN_COUNT;
}

// Where a headless run puts a weapon it was handed.
//
// Not a die roll, which is what it was: the first free mount, and if the fit is
// full, the mount holding the least upgraded weapon. A bot that scatters its
// guns at random is a bot whose build is noise, and the balance numbers are
// read off these runs. Deterministic, so the same seed still gives the same run.
static int bot_mount_choice(const hf_battle *b) {
  // A mod goes on a gun that exists, and the sensible gun is the one that has
  // the least of it: pointing a bot at the mount with the least upgraded weapon
  // would spend a level of incendiary on a gun that already has three.
  if (b->pending_mod < HF_WMOD_COUNT && b->n_weapons > 0) {
    int best = 0;
    for (int i = 1; i < b->n_weapons; i++) {
      if (b->weapons[i].mods[b->pending_mod] < b->weapons[best].mods[b->pending_mod]) best = i;
    }
    return best;
  }
  const int cap = b->mount_cap > 0 ? b->mount_cap : HF_WEAPON_SLOTS;
  for (int i = 0; i < cap; i++) {
    if (i >= b->n_weapons) return i;
  }
  // The weakest gun goes. A mount with a lower-level weapon is the first
  // answer; among equals it is the one that does the least, measured as the
  // damage it puts out per second rather than as a feeling about calibre. On a
  // hull with three mounts that is the difference between a bot trading its
  // machine guns for something heavier — which is what a player would do — and a
  // bot trading away its main gun because it happened to be first in the list,
  // which is what it did, and which measured as a run that got *worse* the more
  // levels it earned.
  int worst = 0;
  for (int i = 1; i < b->n_weapons; i++) {
    const hf_weapon *a = &b->weapons[i], *cand = &b->weapons[worst];
    if (a->level != cand->level) {
      if (a->level < cand->level) worst = i;
      continue;
    }
    const float da = hf_weapon_damage(a) * hf_weapon_pellets(a) / fmaxf(hf_weapon_cooldown(a), 0.01f);
    const float dc = hf_weapon_damage(cand) * hf_weapon_pellets(cand) / fmaxf(hf_weapon_cooldown(cand), 0.01f);
    if (da < dc) worst = i;
  }
  return worst;
}

void hf_battle_open_chest(hf_battle *b, int chest_index) {
  if (b->opening || chest_index < 0 || chest_index >= HF_CHEST_MAX) return;
  hf_chest *c = &b->chests.items[chest_index];
  if (!c->alive) return;

  // The chest is consumed here, not on confirmation: a chest cannot be
  // reopened by closing the screen.
  c->alive = false;
  if (b->chests.live > 0) b->chests.live--;
  b->chests.opened++;

  int levels[HF_WEAPON_SLOTS];
  for (int i = 0; i < b->n_weapons; i++) levels[i] = b->weapons[i].level;

  hf_chest_roll(&b->open_loot, &b->rng, b->weapons, b->n_weapons, levels, b->passives, c->rolls, b->stats.luck);

  b->opening = true;
  b->open_t = 0.0f;
  b->open_shown = 0;
  b->open_done = false;
  b->open_flash = 1.0f;
  b->open_choosing = false;
  b->chests_opened++;
  hf_snd_play(HF_SND_LEVEL_UP);
}

// The picker's answer when what is waiting is a mod: the gun that gets it.
//
// Only a gun that exists can carry one — a mod is not a reason for the fit to
// grow — so a click on an empty row of the picker means the last gun in the fit,
// which is what a player pointing below their guns is pointing at. Nothing is
// silently lost either way: the mod lands on a gun or on the one next to it.
static void place_pending_mod(hf_battle *b, int slot) {
  const uint8_t mod = b->pending_mod;
  b->pending_mod = HF_WMOD_COUNT;
  if (mod >= HF_WMOD_COUNT || b->n_weapons <= 0) return;
  if (slot < 0) slot = 0;
  if (slot >= b->n_weapons) slot = b->n_weapons - 1;
  hf_weapon_add_mod(&b->weapons[slot], mod);
  if (b->weapons[slot].id == HF_WPN_DRONES) ensure_drones(b, &b->weapons[slot]);
}

// The picker's answer: the mount the player chose for the weapon that is
// waiting. One entry point for both routes into the picker — a chest item and a
// level-up card — because it is one screen, and it was two half-screens.
void hf_battle_place_weapon(hf_battle *b, int slot) {
  if (!b->open_choosing) return;
  if (b->pending_mod < HF_WMOD_COUNT) place_pending_mod(b, slot);
  else place_pending_weapon(b, slot);
  b->open_choosing = false;
  hf_snd_play(HF_SND_UI_CLICK);
}

// Refusing what was offered.
//
// With six mounts full — which is where every run ends up — a chest weapon, a
// weapon card and a weapon evolution all cost a gun, and every answer on every
// one of those screens took something. "Give me the option to refuse" was the
// report, and it is exact: the card screen had three answers and all three were
// yes.
//
// The refusal is honest about what it costs. A refused card spends the level it
// was offered for — banking it would turn a refusal into a saving, and a run
// could then hoard levels and spend them all at the end. A refused weapon is
// thrown away.
void hf_battle_decline(hf_battle *b) {
  if (b->open_choosing) {
    // The picker: throw the weapon away and install nothing. A chest reveal
    // behind it carries on from where it stopped — the chest was not refused,
    // that one item was — and its clock is left exactly where the picker froze
    // it, so the next item still gets its own spin.
    b->pending_weapon = HF_WPN_COUNT;
    b->pending_mod = HF_WMOD_COUNT;
    b->open_choosing = false;
    hf_snd_play(HF_SND_UI_CLICK);
    return;
  }
  if (b->choosing) {
    b->pending_levels--;
    if (b->pending_levels > 0) {
      hf_cards_build(b->cards, &b->rng, b->weapons, b->n_weapons, b->passives);
    } else {
      b->choosing = false;
    }
    hf_snd_play(HF_SND_UI_CLICK);
    return;
  }
  if (b->opening && b->open_done) {
    // The reveal is over and the screen is only waiting to be closed.
    b->opening = false;
    hf_snd_play(HF_SND_UI_CLICK);
  }
}

void hf_battle_confirm_chest(hf_battle *b, int choice) {
  if (!b->opening) return;
  if (b->open_choosing) {
    hf_battle_place_weapon(b, choice);
    // Everything after the weapon still has to resolve.
    b->open_t = (float)(b->open_shown + 1) * HF_CHEST_ITEM_TIME;
    return;
  }
  if (!b->open_done) {
    // A keypress skips ahead to the next lock rather than to the end: the
    // player can hurry the reveal, not skip it.
    const int next = b->open_shown + 1;
    b->open_t = (float)next * HF_CHEST_ITEM_TIME + HF_CHEST_SPIN_TIME;
    return;
  }
  b->opening = false;
  hf_snd_play(HF_SND_UI_CLICK);
}

// Advances the reveal. Runs only while the screen is up.
static void tick_chest_screen(hf_battle *b, float dt) {
  if (b->open_flash > 0.0f) b->open_flash = fmaxf(0.0f, b->open_flash - dt * 2.6f);
  if (b->open_choosing || b->open_done) return;

  // The suspense is for the player. A headless run is not watching, so it is
  // not going to spend eight seconds of simulated time per chest on a reveal
  // nobody sees — that time is real work for every long test in the suite.
  b->open_t += b->interactive ? dt : dt * 8.0f;
  const int total = b->open_loot.n + (b->open_loot.evolved ? 1 : 0);

  // Lock in every item whose moment has passed. A loop rather than an if, so a
  // long frame cannot leave the reveal stuck between two items.
  while (b->open_shown < total) {
    const float lock_at = (float)b->open_shown * HF_CHEST_ITEM_TIME + HF_CHEST_SPIN_TIME;
    if (b->open_t < lock_at) break;

    const bool evo_slot = b->open_loot.evolved && b->open_shown == 0;
    if (evo_slot) {
      // The jackpot: the weapon is replaced in place, keeping its slot.
      const uint8_t slot = b->open_loot.evolved_slot;
      if (slot < HF_WEAPON_SLOTS) hf_weapon_init(&b->weapons[slot], (hf_weapon_id)b->open_loot.evolved_to);
      hf_snd_play(HF_SND_BOSS_ARRIVE);
      b->shake = fmaxf(b->shake, 0.35f);
    } else {
      const int idx = b->open_shown - (b->open_loot.evolved ? 1 : 0);
      if (idx >= 0 && idx < b->open_loot.n) apply_chest_item(b, &b->open_loot.items[idx]);
    }
    b->open_flash = 1.0f;
    b->open_shown++;
    if (b->open_choosing) return; // the player has a decision to make
  }

  if (b->open_shown >= total) b->open_done = true;
}

// ── progression ──────────────────────────────────────────────────────────────

// Applies the recomputed stats to the live player.
//
// Everything is scaled as a ratio against the previous totals, so that taking
// a card mid-fight does not repair the ship. A module at half health stays at
// half health; it just has more health to be at half of.
static void apply_stats(hf_battle *b) {
  hf_ship *p = &b->player;

  const float sh_ratio = b->stats_prev.shield_mul > 0.0f ? b->stats.shield_mul / b->stats_prev.shield_mul : 1.0f;
  const float ar_ratio = b->stats_prev.armor_mul > 0.0f ? b->stats.armor_mul / b->stats_prev.armor_mul : 1.0f;
  const float md_ratio = b->stats_prev.module_mul > 0.0f ? b->stats.module_mul / b->stats_prev.module_mul : 1.0f;

  if (sh_ratio != 1.0f) {
    const float frac = p->shield_max > 0.0f ? p->shield / p->shield_max : 1.0f;
    p->shield_max *= sh_ratio;
    p->shield = p->shield_max * frac;
  }
  if (ar_ratio != 1.0f) {
    // Per plate, so a hull that has already lost plating somewhere does not get
    // it back by taking an upgrade — and so the aggregate cannot drift away
    // from what the modules are actually carrying.
    const int nmods_now = p->design ? p->design->n_mods : 0;
    p->armor_max *= ar_ratio;
    for (int i = 0; i < nmods_now; i++) {
      p->armor_mod_max[i] *= ar_ratio;
      p->armor_mod[i] *= ar_ratio;
    }
    hf_ship_refresh_armor(p);
  }
  if (md_ratio != 1.0f) {
    for (int i = 0; i < p->design->n_mods; i++) {
      if (!p->alive[i]) continue;
      const int base = p->design->mods[i].hp_max;
      int new_max = (int)((float)base * b->stats.module_mul + 0.5f);
      if (new_max > 255) new_max = 255;
      if (new_max < 1) new_max = 1;
      // Current hit points keep the same fraction of the new maximum.
      const int cur = p->hp[i];
      int scaled = (int)((float)cur * md_ratio + 0.5f);
      if (scaled > new_max) scaled = new_max;
      if (scaled < 1) scaled = 1;
      p->hp[i] = (uint8_t)scaled;
    }
  }

  b->stats_prev = b->stats;
  b->pickup_radius = b->stats.pickup_radius;
}

void hf_battle_choose(hf_battle *b, int card_index) {
  if (!b->choosing || card_index < 0 || card_index >= HF_CARD_CHOICES) return;
  // A weapon waiting for a mount owns the decision. Answering a second card
  // while the first weapon is still in the air overwrote `pending_weapon`, and
  // the weapon the player had already been granted went nowhere: the picker is
  // answered first, then the next card.
  if (b->open_choosing) return;
  hf_snd_play(HF_SND_UI_CLICK);

  const hf_card c = b->cards[card_index];
  switch (c.kind) {
    case HF_CARD_WEAPON_NEW:
      offer_weapon(b, (hf_weapon_id)c.id);
      break;
    case HF_CARD_WEAPON_UP:
      // A weapon upgrade targets the slot holding that weapon, not the slot
      // the card happened to be generated for.
      for (int i = 0; i < b->n_weapons; i++) {
        if (b->weapons[i].id != c.id) continue;
        if (b->weapons[i].level < HF_WEAPON_MAX_LEVEL) b->weapons[i].level++;
        if (b->weapons[i].id == HF_WPN_DRONES) ensure_drones(b, &b->weapons[i]);
        break;
      }
      break;
    case HF_CARD_PASSIVE:
    default:
      if (b->passives[c.id] < HF_PASSIVES[c.id].max_level) b->passives[c.id]++;
      hf_stats_recompute(&b->stats, b->passives);
      apply_stats(b);
      break;
    case HF_CARD_WEAPON_MOD:
      offer_mod(b, c.id);
      break;
  }

  b->pending_levels--;
  if (b->pending_levels > 0) {
    hf_cards_build(b->cards, &b->rng, b->weapons, b->n_weapons, b->passives);
  } else {
    b->choosing = false;
  }
}

static void gain_xp(hf_battle *b, float amount) {
  b->xp += amount * b->stats.xp_mul;
  while (b->xp >= b->xp_next) {
    b->xp -= b->xp_next;
    // The curve is gentle on purpose: a run should reach level forty or so,
    // which only works if the threshold does not explode.
    // 1.13 made a twenty-minute run worth seven levels, which is not a build,
    // it is a rounding error: the whole point of the loop is that the player
    // makes dozens of choices and can see the ship they have assembled. 1.065
    // puts a full run at thirty-odd levels, which is roughly what the upgrade
    // pool can absorb (six weapons to level eight, nine passives to five).
    b->xp_next *= 1.065f;
    b->level++;
    b->pending_levels++;
    b->levels_gained++;
  }
  if (b->pending_levels > 0 && !b->choosing) {
    hf_snd_play(HF_SND_LEVEL_UP);
    b->choosing = true;
    hf_cards_build(b->cards, &b->rng, b->weapons, b->n_weapons, b->passives);
  }
}

// Banks the finished run. Idempotent on purpose: the summary screen is drawn
// for many frames and the record must be written once.
uint64_t hf_battle_bank_run(hf_battle *b, hf_meta *meta) {
  if (!meta || b->outcome == HF_RUN_ACTIVE || b->outcome_banked) return 0;
  const uint64_t earned =
      hf_meta_award(b->kills, b->level, b->survived_time, b->outcome == HF_RUN_WON) + b->salvage;
  hf_meta_record_run(meta, b->kills, b->level, b->survived_time, b->outcome == HF_RUN_WON);
  if (b->persist_meta) hf_meta_save(meta);
  b->outcome_banked = true;
  return earned;
}

// The other way a run ends: the player leaves.
//
// This is deliberately the same ending a death produces, field for field that
// the rest of the simulation reads, because everything downstream of an outcome
// is already correct for it -- spawning stops, the wing is recalled, the clock
// stops at the moment the run ended, and hf_battle_bank_run pays the kills,
// levels and time the run had actually earned. Not a new outcome value: the
// record has wins and losses, and a run walked away from is a loss.
//
// Not the shake or the flash, though. Those are the ship coming apart, and
// nobody is there to see it.
void hf_battle_abandon_run(hf_battle *b) {
  if (!b || b->outcome != HF_RUN_ACTIVE) return;
  b->outcome = HF_RUN_DEAD;
  b->outcome_at = b->run_time;
  b->n_drones = 0;
  hf_strike_pool_init(&b->strikes);
  b->spawn_enabled = false;
}

// ── the tick ─────────────────────────────────────────────────────────────────

// The scripted pilots.
//
// These are measuring instruments, not opponents, and the first version was a
// bad instrument: "kite" fled from the nearest threat regardless of distance,
// so it spent the whole run outside its own weapon range, killed almost
// nothing, and reported a game that was far more passive than it is. A pilot
// that never shoots cannot tell you whether the guns work.
//
// So each one now holds a fighting distance instead of an absolute direction.
static void tick_player(hf_battle *b, SDL_Renderer *ren, float dt) {
  hf_ship *p = &b->player;

  // A hull with guns of its own is steered, not pointed.
  //
  // The two kinds of ship in this game are handled differently on purpose. A
  // hull whose guns are bolted to it is flown like a twin-stick shooter: the
  // nose follows the pointer and WASD slides it about in world axes. A hull
  // whose guns are *mounts* — which is what a declared hardpoint means, and what
  // Filia is — has its barrels aimed by the pointer and its course set by the
  // helm: W and S along her own keel, A and D on the manoeuvring thrusters. The
  // pointer is a gun aim, not a course.
  const bool keyed = hf_fit_is_broadside(b->weapons, b->n_weapons) ||
                     (b->player.design && b->player.design->n_hardpoints > 0);

  const float mass = player_mass_mul(b);
  const float thrust = player_thrust_mul(b);
  const float spool = hf_ship_spool(p->design);
  float ax, ay;
  if (keyed) {
    // What the helm is asking for, in the hull's own frame: `fwd` along the keel
    // and `lat` across it — and then what the engines are *actually* doing.
    //
    // This is the whole of "the ship has to be heavy". A command is not a
    // velocity: the drive winds up towards the commanded setting and winds down
    // when it is let go, and the thrusters answer the stick the same way, so a
    // hundred-metre hull takes seconds to get going, coasts when the throttle
    // closes, and does not stop turning on the frame the key comes up. The two
    // ramped numbers are also the picture — the plume is drawn from `drive` and
    // the sideways puffs from `steer` — which is what makes the flame the
    // engine's output rather than a decoration proportional to speed.
    //
    // Forward is where the bow points. `in_y` is negative for W, so the forward
    // component is its negation, and S backs her down at a third of the power: a
    // hundred-metre hull does not reverse like a car, and "slow astern" is the
    // whole of what the sheet gives her for it. Astern goes into the same
    // `drive` number with a negative sign, so backing down is a spool-down
    // through zero and then a spool-up the other way — the ship stops before it
    // goes backwards, and that pause is the mass.
    const float fwd = -b->in_y * (b->in_y > 0.0f ? HF_PLAYER_REVERSE_FRACTION : 1.0f);
    const float turn_cmd = (b->in_turn > 0.01f || b->in_turn < -0.01f) ? b->in_turn : 0.0f;
    p->drive = hf_ship_spool_step(p->drive, fwd, spool, dt);
    // The thrusters serve the slide and the turn together and are one number:
    // what the picture needs is which way they are pushing, and what the
    // simulation needs is how much of them is wound up.
    const float rcs = b->in_x + turn_cmd * 0.55f;
    p->steer = hf_ship_spool_step(p->steer, rcs > 1.0f ? 1.0f : (rcs < -1.0f ? -1.0f : rcs), spool * 1.6f, dt);
    const float out = HF_PLAYER_ACCEL * thrust;
    // Sideways is the thrusters only, and it goes as their spool: the slide
    // answers the stick over about a second, and a hull sliding with its
    // nozzles cold does not happen. A turn on its own does not translate her —
    // the nozzles' couple turns the hull — so the slide is driven by the helm's
    // own `in_x` and only gated by how far the thrusters have wound up.
    const float gate = fabsf(p->steer);
    const float lat = b->in_x * gate;
    ax = (sinf(p->rot) * p->drive + cosf(p->rot) * lat) * out;
    ay = (-cosf(p->rot) * p->drive + sinf(p->rot) * lat) * out;
  } else {
    // A hull whose guns are bolted on is still flown like a twin-stick shooter:
    // the nose follows the pointer and WASD slides it about. It gets no spool,
    // and that is deliberate rather than an oversight — this is the arcade half
    // of the roster, the hulls with no mounts on them, and the two kinds of ship
    // are handled differently on purpose.
    ax = b->in_x * HF_PLAYER_ACCEL * thrust;
    ay = b->in_y * HF_PLAYER_ACCEL * thrust;
    p->drive = 0.0f;
    p->steer = 0.0f;
  }
  const float k = 1.0f / (1.0f + HF_PLAYER_DRAG * dt);
  p->vx = (p->vx + ax * dt) * k;
  p->vy = (p->vy + ay * dt) * k;

  const float sp2 = p->vx * p->vx + p->vy * p->vy;
  const float vmax = HF_PLAYER_MAX_SPEED * mass;
  if (sp2 > vmax * vmax) {
    const float s = vmax / sqrtf(sp2);
    p->vx *= s;
    p->vy *= s;
  }
  p->x += p->vx * dt;
  p->y += p->vy * dt;

  // The nose follows where the player is pointing.
  //
  // It used to follow the nearest enemy, which meant the ship fought the
  // player for control of their own guns: you would aim at something and the
  // hull would rotate away to face whatever the game preferred. With fixed
  // weapons that is not a quirk, it is an unplayable game.
  // Steering, in the order the player expects it: a held turn key turns the hull
  // and owns the decision; otherwise the pointer steers, as it always has. A fit
  // built around barbettes never steers with the pointer — a broadside fights
  // where it is pointed and the cursor is a gun aim, not a course.
  const bool broadside = keyed;
  float want = p->rot;
  if (broadside && (b->in_turn > 0.01f || b->in_turn < -0.01f)) {
    // The commanded angle is where the hull would be at full turn rate; how much
    // of it she actually comes round by is the thrusters' own spool above, so a
    // heavy hull leans into a turn and then coasts out of it instead of snapping
    // to the new heading and stopping dead on the frame the key comes up.
    const float rate = HF_PLAYER_TURN * player_turn_mul(b) * hf_ship_manoeuvre(p) * dt;
    want = p->rot + (b->in_turn > 0.0f ? rate : -rate) * fabsf(p->steer);
  } else if (b->aim_valid && !broadside) {
    want = atan2f(b->aim_x - p->x, -(b->aim_y - p->y));
  } else if (sp2 > 100.0f && !broadside) {
    want = atan2f(p->vx, -p->vy);
  }
  float d = want - p->rot;
  while (d > 3.14159265f) d -= 6.28318531f;
  while (d < -3.14159265f) d += 6.28318531f;
  // Manoeuvring thrusters scale how fast the nose comes round, and they are
  // modules like anything else: shoot them off and the ship stops answering the
  // stick as quickly. This is the whole of what makes them worth having — an
  // animated plume that cannot be damaged is decoration.
  const float max_turn = HF_PLAYER_TURN * player_turn_mul(b) * hf_ship_manoeuvre(p) * dt;
  p->rot += (d > max_turn) ? max_turn : ((d < -max_turn) ? -max_turn : d);

  if (p->flash > 0.0f) p->flash = fmaxf(0.0f, p->flash - dt * 4.5f);
  hf_ship_tick_shield(p, dt, HF_PLAYER_SHIELD_REGEN);
}

// How long the guns stay on a target before looking around again. Long enough
// to actually finish something, short enough to react to a threat that appears
// on the other side.
#define HF_FOCUS_SECONDS 2.6f

// The hull worth shooting: keep the current one while it lives, is not a wreck
// and has not drifted out of range, and only then look for a new one.
static int choose_target(hf_battle *b, float dt) {
  if (b->focus_time > 0.0f) b->focus_time -= dt;

  const int cur = b->focus_enemy;
  if (cur >= 0 && cur < HF_ENEMY_MAX) {
    const hf_enemy *e = &b->enemies.items[cur];
    if (e->alive && !e->ship.destroyed && b->focus_time > 0.0f) {
      const float dx = e->ship.x - b->player.x, dy = e->ship.y - b->player.y;
      if (dx * dx + dy * dy < 1400.0f * 1400.0f) return cur;
    }
  }

  const int near = hf_battle_nearest_enemy(b, b->player.x, b->player.y, 1400.0f);
  b->focus_enemy = near;
  b->focus_time = HF_FOCUS_SECONDS;
  return near;
}

// The nearest enemy whose bearing is inside `arc` of the ship's nose.
//
// A turret is forgiving, not magic: it still has to be pointed roughly at the
// fight, which is what stops a hull from firing backwards while running away
// and makes the arc a stat worth reading on the card.
// What a gun can see, in one place.
//
// A hull that declares its mounts says where each one's field of fire is centred
// and how wide it is; a hull that declares nothing keeps the weapon table's own
// answer, which is "within `arc` of the nose, or of a beam for a barbette". Both
// are the same question asked of the same selector, which is why this is a
// structure rather than a second function.
typedef struct {
  bool declared;
  float bearing;
  float arc;
  uint8_t mount;
} hf_fire_field;

static bool field_covers(const hf_fire_field *f, float off) {
  return f->declared ? hf_field_in_arc(off, f->bearing, f->arc) : hf_mount_in_arc(f->mount, off, f->arc);
}

// The field of fire of the gun in `slot`, as the hull sees it.
static hf_fire_field gun_field(const hf_battle *b, int slot) {
  hf_fire_field f;
  const hf_weapon *w = &b->weapons[slot];
  const hf_weapon_def *def = &HF_WEAPONS[w->id];
  const hf_hardpoint *hp = gun_mount(b, slot);
  f.declared = (hp != NULL);
  f.bearing = hp ? hp->bearing : 0.0f;
  f.arc = hp ? hp->arc : def->arc;
  f.mount = def->mount;
  return f;
}

static int nearest_enemy_in_arc(const hf_battle *b, float x, float y, float range, const hf_fire_field *field) {
  hf_battle *m = (hf_battle *)b;
  const int n = hf_spatial_query(&b->hash, x, y, range, m->query_buf, m->query_cap);

  // The nose points along (sin rot, -cos rot), so its bearing is the inverse
  // of that — atan2 of the y component first. Writing it the other way round
  // put the arc ninety degrees off and nothing with a mount ever fired.
  const float nose = atan2f(-cosf(b->player.rot), sinf(b->player.rot));
  int best = -1;
  float best_d2 = 0.0f;
  const float r2 = range * range;
  for (int i = 0; i < n; i++) {
    const hf_enemy *e = &b->enemies.items[m->query_buf[i]];
    if (!e->alive || e->ship.destroyed) continue;
    const float dx = e->ship.x - x, dy = e->ship.y - y;
    const float d2 = dx * dx + dy * dy;
    // Inclusive at the boundary: a target sitting exactly at maximum range is
    // in range. Folding the limit into the "best so far" comparison instead
    // silently excluded it, which is the kind of off-by-a-hair that only shows
    // up when a test happens to stage something at exactly the wrong distance.
    if (d2 > r2) continue;
    if (best >= 0 && d2 >= best_d2) continue;

    float off = atan2f(dy, dx) - nose;
    while (off > 3.14159265f) off -= 6.28318531f;
    while (off < -3.14159265f) off += 6.28318531f;
    if (!field_covers(field, off)) continue;

    best_d2 = d2;
    best = m->query_buf[i];
  }
  return best;
}

// The nearest hostile aircraft inside a mount's arc.
//
// The hull version of this is directly above and the test is deliberately the
// same, arc included: a fixed mount that answered an aircraft behind the ship
// would be aiming itself, and aiming itself is the one thing a fixed mount never
// does. Aircraft are not hulls — they are not in the spatial index and there are
// never many of them — so this is a short walk over a small pool.
static int nearest_craft_in_arc(const hf_battle *b, float x, float y, float range, const hf_fire_field *field,
                               float *ox, float *oy,
                                float *ovx, float *ovy) {
  const float nose = atan2f(-cosf(b->player.rot), sinf(b->player.rot));
  int best = -1;
  float best_d2 = range * range;
  for (int i = 0; i < HF_STRIKE_MAX; i++) {
    const hf_strike *c = &b->strikes.items[i];
    if (!c->alive || c->from_player) continue;
    const float dx = c->x - x, dy = c->y - y;
    const float d2 = dx * dx + dy * dy;
    if (d2 > best_d2) continue;
    float off = atan2f(dy, dx) - nose;
    while (off > 3.14159265f) off -= 6.28318531f;
    while (off < -3.14159265f) off += 6.28318531f;
    if (!field_covers(field, off)) continue;
    best_d2 = d2;
    best = i;
    *ox = c->x;
    *oy = c->y;
    *ovx = c->vx;
    *ovy = c->vy;
  }
  return best;
}

static void tick_weapons(hf_battle *b, SDL_Renderer *ren, float dt) {
  const int near = choose_target(b, dt);

  for (int i = 0; i < b->n_weapons; i++) {
    hf_weapon *w = &b->weapons[i];
    if (w->cd > 0.0f) w->cd -= dt;
    if (w->recoil > 0.0f) w->recoil = fmaxf(0.0f, w->recoil - dt * 6.0f);
    if (w->flash > 0.0f) w->flash = fmaxf(0.0f, w->flash - dt * 9.0f);
    // Barrels that are turning keep turning: a gun with time left on its
    // cooldown has just fired and is still being worked.
    hf_weapon_spin_tick(w, dt, w->cd > 0.0f);

    const hf_weapon_def *def = &HF_WEAPONS[w->id];
    const hf_hardpoint *hp = gun_mount(b, i);
    const hf_fire_field field = gun_field(b, i);
    // The nose, as a bearing: everything about arcs and fields is measured off
    // it, and the hull's own rotation is the only thing that moves it.
    const float nose = b->player.rot - 1.5707963f;

    // What the barrels are being asked for, and whether the gun may shoot once
    // they get there. A gun that has no target still swings — to its rest
    // bearing, which is the middle of its own field of fire.
    float want = nose + (hp ? hp->bearing : 0.0f);
    bool have_want = true;
    bool may_fire = true;

    float tx = 0.0f, ty = 0.0f, tvx = 0.0f, tvy = 0.0f;
    bool has_target = false;
    // What a point-defence mount went for, so that after the shot the same
    // choice can be answered with the burst that brings a round down. Only the
    // point-defence mounts ever move it off HF_PD_NOTHING.
    int pd_pick = HF_PD_NOTHING;

    // Aircraft first — for every mount, not only the point-defence ones.
    //
    // The auto-aim only ever picked hulls, so a wing of strike craft could kill a
    // ship whose six guns were all trained on a frigate two hundred metres
    // further away: measured on the duel bot, an enemy carrier's aircraft took a
    // twenty-minute run that reached the end of level three and turned it into a
    // death at eleven minutes, and no amount of piloting answered them. An
    // aircraft is the thing that is shooting at the ship, so it is the thing the
    // guns shoot at — inside a short reach, because beyond that a gun that
    // abandoned a wounded capital for a speck on the horizon would be a gun the
    // player cannot steer.
    if (!is_point_defence(w->id) && b->strikes.live_enemy > 0) {
      const float reach = def->range < HF_STRIKE_ENGAGE ? def->range : HF_STRIKE_ENGAGE;
      float ax = 0.0f, ay = 0.0f, avx = 0.0f, avy = 0.0f;
      const int craft = (def->mount == HF_MOUNT_OMNI)
                            ? hf_strike_nearest_hostile(&b->strikes, true, b->player.x, b->player.y, reach, &ax, &ay,
                                                        &avx, &avy)
                            : nearest_craft_in_arc(b, b->player.x, b->player.y, reach, &field, &ax, &ay, &avx, &avy);
      if (craft >= 0) {
        if (def->mount == HF_MOUNT_FIXED) {
          // A fixed mount still aims where the hull points; the aircraft only
          // decides that the gun is willing to fire.
          tx = b->player.x + sinf(b->player.rot) * def->range;
          ty = b->player.y - cosf(b->player.rot) * def->range;
        } else {
          tx = ax;
          ty = ay;
          tvx = avx;
          tvy = avy;
        }
        has_target = true;
      }
    }

    // The mouse is the aim. The user asked for it plainly: the crosshair is the
    // point, and the guns fire at it.
    //
    // Everything below this is what a hull does when nobody is pointing — an
    // aircraft already in the air, then point defence picking for itself, then
    // whatever happens to be in the arc — and it was reaching all of that with
    // a hand on the mouse. A gun that fires at what it prefers while the
    // crosshair sits somewhere else is exactly the complaint.
    //
    // No lead is applied, because there is nothing at the point to lead: aiming
    // at a place means the round goes to the place, and hitting something that
    // moved is the player's problem, which is the same bargain a fixed mount
    // already makes.
    //
    // One exception, and it is the flak: an aircraft already chosen above keeps
    // the gun. That is the whole of "flak works by itself against the aircraft
    // from the carriers" — the mount is the anti-air gun, the mouse is free for
    // the capital it is circling, and every other mount still fires exactly
    // where the player points.
    const bool flak_has_air = has_target && is_flak(w->id);
    if (b->aim_valid && !flak_has_air) {
      tx = b->aim_x;
      ty = b->aim_y;
      // A person's crosshair has no velocity and the round goes where they point
      // — that is the bargain the mouse makes. A bot's aim point carries the
      // target's motion, because a bot has no hands to lead with.
      tvx = b->aim_vx;
      tvy = b->aim_vy;
      has_target = true;
    } else if (has_target) {
      // An aircraft has already been chosen; nothing below may override it.
    } else if (def->mount == HF_MOUNT_OMNI) {
      // "Point defence: fires on its own at whatever comes closest" was the
      // mount's promise and never the gun's behaviour, because closest is not
      // the same question as most dangerous. The order below is the weapon: an
      // aircraft first, because it will still be there in ten seconds; then an
      // incoming round slow enough to intercept; and a hull only when there is
      // nothing else, which is where an omni mount's damage is worth least.
      if (is_point_defence(w->id)) {
        pd_pick = hf_strike_pd_pick(&b->strikes, &b->shots, true, b->player.x, b->player.y, def->range, &tx, &ty,
                                    &tvx, &tvy);
        has_target = (pd_pick != HF_PD_NOTHING);
      }
      if (!has_target && near >= 0) {
        const hf_ship *t = &b->enemies.items[near].ship;
        tx = t->x;
        ty = t->y;
        tvx = t->vx;
        tvy = t->vy;
        has_target = true;
      }
    } else {
      const int in_arc = nearest_enemy_in_arc(b, b->player.x, b->player.y, def->range, &field);
      if (in_arc >= 0) {
        const hf_ship *t = &b->enemies.items[in_arc].ship;
        has_target = true;
        if (def->mount == HF_MOUNT_FIXED) {
          // A fixed gun does not aim at the target; it aims where the hull
          // points. Leading is then the player's job, and that is the whole
          // reason to put one on the ship.
          tx = b->player.x + sinf(b->player.rot) * def->range;
          ty = b->player.y - cosf(b->player.rot) * def->range;
          tvx = tvy = 0.0f;
        } else {
          tx = t->x;
          ty = t->y;
          tvx = t->vx;
          tvy = t->vy;
        }
      } else {
        w->hold_ticks++;
        // Nothing in the arc. The barrels still swing — a turret is seen to come
        // round onto a target before it can shoot, and the swing is the only
        // thing that tells the player why a gun is silent.
        want = nose + (hp ? hp->bearing : 0.0f);
        have_want = true;
        may_fire = false;
      }
    }

    // What counts as on target for this gun against this target.
    //
    // A hundred-metre hull two hundred metres away subtends about half a radian,
    // and a shell that bursts on its flank has done its job. Judging a mount by
    // a fixed three degrees instead meant a turret chasing a fighter across its
    // own beam never fired at all — the closer the fight, the less it shot,
    // which is the exact opposite of what a close-range gun is for.
    if (has_target) {
      const float ddx = tx - b->player.x, ddy = ty - b->player.y;
      const float dist = sqrtf(ddx * ddx + ddy * ddy);
      const hf_ship *t = (near >= 0 && near < HF_ENEMY_MAX) ? &b->enemies.items[near].ship : NULL;
      const float t_radius = (t && t->design) ? t->design->length * 0.5f : 24.0f;
      w->aim_tol = atan2f(t_radius + def->blast * 0.5f, dist > 1.0f ? dist : 1.0f);
      if (w->aim_tol < HF_AIM_ON_TARGET) w->aim_tol = HF_AIM_ON_TARGET;
    } else {
      w->aim_tol = HF_AIM_ON_TARGET;
    }

    // Where the barrels are being asked to point.
    //
    // The gun's own lead, taken from its own mount: a machine gun and a howitzer
    // firing at the same crossing fighter want two different bearings, and on a
    // hundred-metre hull the barrel's position matters as much as the lead does.
    if (may_fire) want = hf_weapon_bearing(w, &b->player, tx, ty, tvx, tvy);

    // Swing the barrels, and fire only if they arrived.
    //
    // This is the whole of what a traverse rate is: the mount is a mass on a
    // ring, the barrels come round at their own speed, and a round leaves along
    // the barrel rather than along the line from the middle of the ship to
    // wherever the crosshair happens to be. A battleship's turret arriving late
    // is what makes flanking one a tactic; a machine gun on a pintle arriving
    // first is what makes a nest worth having.
    if (have_want) {
      float want_abs = want;
      if (hp) {
        // A declared mount covers a field, and the barrels stop at its edge
        // rather than tracking something they can never shoot.
        float off = want - nose;
        while (off > 3.14159265f) off -= 6.28318531f;
        while (off < -3.14159265f) off += 6.28318531f;
        if (!hf_field_in_arc(off, hp->bearing, hp->arc)) {
          want_abs = nose + hf_field_clamp(off, hp->bearing, hp->arc);
          may_fire = false;
          w->field_ticks++;
        }
      } else if (!hf_mount_in_arc(def->mount, want - nose, def->arc)) {
        // A mount whose arc the target is outside: the hull's own mounts have
        // always held fire here, and a declared one has just been handled above.
        may_fire = false;
      }
      const float traverse = (hp && hp->traverse > 0.0f) ? hp->traverse : hf_weapon_traverse(def);
      hf_weapon_track(w, want_abs, traverse, dt);
    }

    // The nest rule: a gun in a beam nest cannot fire while one of the ship's
    // centre-line mounts is laid across that side. The turret wins the quarter it
    // is pointed into — it is the bigger gun and the one the player is aiming.
    if (may_fire && nest_is_masked(b, hp)) {
      may_fire = false;
      w->masked = 1;
      w->masked_ticks++;
    } else {
      w->masked = 0;
    }
    if (!may_fire) {
      if (!has_target) w->hold_ticks++;
      continue;
    }
    if (!hf_weapon_on_target(w)) w->swing_ticks++;

    // The trigger. A player's gun does not fire itself: the cooldown is theirs to
    // spend and the round leaves the barrel while the button is held, so a click
    // is one volley and a held button is a stream at the gun's own rate. Two
    // things are exempt, and they are the whole exemption — point defence and the
    // flak are the mounts whose job is what is coming at the ship rather than
    // what is in front of it. And a headless run keeps the old behaviour,
    // because a bot has no hands: every balance number was measured that way.
    if (b->interactive && !b->firing_hold && !is_point_defence(w->id) && !is_flak(w->id)) continue;

    bool did_fire = false;
    const hf_fire_mode mode =
        hf_weapon_try_fire(w, &b->shots, &b->player, tx, ty, tvx, tvy, has_target, &b->rng, &did_fire);
    if (!did_fire) continue;
    b->shots_fired++;
    hf_snd_play((hf_snd_id)(HF_SND_SHOT_AUTOCANNON + (int)w->id));

    // A point-defence burst is a tracer stream, and the round it fires is far too
    // small and far too fast to read on its own — at nine hundred units a second
    // a round is a ten-pixel dash that is gone in a third of a second. So the
    // burst draws the line it fired along, the way the beam weapons do. Without
    // it the mount works and the player cannot see that it is working, which for
    // a weapon whose whole job is reassurance is the same as not working.
    if (is_point_defence(w->id)) {
      float mx = 0.0f, my = 0.0f;
      hf_weapon_muzzle(w, &b->player, &mx, &my);
      // White, not the weapon's own colour: the player's shield bubble is drawn
      // in almost exactly the cyan the PD laser fires in, so a cyan tracer
      // crossing it disappears exactly when it matters. Tracer fire is white in
      // every war film ever made for the same reason.
      spawn_shotfx(b, HF_SHOTFX_BEAM, mx, my, tx, ty, 0.13f, 1.4f, HF_WHITE_F);
    }

    switch (mode) {
      case HF_FIRE_HITSCAN:
        resolve_hitscan(b, ren, w, tx, ty);
        break;
      case HF_FIRE_CHAIN:
        // The chain starts at the body the gun is actually pointed at.
        resolve_chain(b, ren, w, nearest_enemy_in_arc(b, b->player.x, b->player.y, def->range, &field), tx, ty);
        break;
      case HF_FIRE_DRONE:
        ensure_drones(b, w);
        break;
      default:
        break;
    }

    // The half of point defence no projectile can do: a missile or a shell
    // inside the envelope comes down, and the burst is drawn from the muzzle to
    // where it came apart. A bullet is not on that list — it crosses a
    // three-hundred-unit envelope in a third of a second, which is faster than
    // a mount can traverse onto it — so the player's ordinary gunfire keeps
    // working against a point-defence hull and their missiles do not. That is
    // the trade the mount exists to offer.
    if (pd_pick != HF_PD_NOTHING) {
      const hf_strike_ctx sc = strike_ctx(b);
      float ix = 0.0f, iy = 0.0f;
      if (hf_strike_pd_intercept(&b->strikes, &sc, true, b->player.x, b->player.y, def->range, &ix, &iy)) {
        float mx = 0.0f, my = 0.0f;
        hf_weapon_muzzle(w, &b->player, &mx, &my);
        spawn_shotfx(b, HF_SHOTFX_BEAM, mx, my, ix, iy, 0.07f, 1.6f,
                     hf_rgb(def->rgb[0], def->rgb[1], def->rgb[2]));
      }
    }
  }
}

// Homing rounds steer here rather than in the projectile pool, because only
// this layer knows where the enemies are.
static void steer_projectiles(hf_battle *b, float dt) {
  for (int i = 0; i < HF_PROJ_MAX; i++) {
    hf_proj *p = &b->shots.items[i];
    if (!p->alive || p->homing <= 0.0f) continue;

    float tx, ty;
    bool have = false;
    if (p->from_player) {
      if (p->target >= 0 && p->target < HF_ENEMY_MAX && b->enemies.items[p->target].alive &&
          !b->enemies.items[p->target].ship.destroyed) {
        tx = b->enemies.items[p->target].ship.x;
        ty = b->enemies.items[p->target].ship.y;
        have = true;
      } else {
        // The target died or was never assigned: pick a new one, which is what
        // makes a salvo look like it is hunting rather than falling.
        const int near = hf_battle_nearest_enemy(b, p->x, p->y, 900.0f);
        if (near >= 0) {
          p->target = (int16_t)near;
          tx = b->enemies.items[near].ship.x;
          ty = b->enemies.items[near].ship.y;
          have = true;
        }
      }
    } else {
      tx = b->player.x;
      ty = b->player.y;
      have = true;
    }
    if (!have) continue;

    const float want = atan2f(ty - p->y, tx - p->x);
    const float cur = atan2f(p->vy, p->vx);
    float d = want - cur;
    while (d > 3.14159265f) d -= 6.28318531f;
    while (d < -3.14159265f) d += 6.28318531f;
    const float max_turn = p->homing * dt;
    const float turn = (d > max_turn) ? max_turn : ((d < -max_turn) ? -max_turn : d);

    const float speed = sqrtf(p->vx * p->vx + p->vy * p->vy);
    const float ang = cur + turn;
    p->vx = cosf(ang) * speed;
    p->vy = sinf(ang) * speed;
  }
}

// How finely a round's path is sampled. The hull test has a reach of roughly
// one cell, so samples closer together than that cannot miss.
#define HF_HIT_SAMPLE 5.0f

static void resolve_collisions(hf_battle *b, SDL_Renderer *ren) {
  for (int i = 0; i < HF_PROJ_MAX; i++) {
    hf_proj *p = &b->shots.items[i];
    if (!p->alive) continue;

    // Sweep the segment the round covered this tick rather than testing the
    // point it ended on. Everything faster than a cell per tick — which is
    // every weapon in the game — would otherwise pass straight through a hull.
    const float seg_x = p->x - p->px, seg_y = p->y - p->py;
    const float seg_len = sqrtf(seg_x * seg_x + seg_y * seg_y);
    int steps = (int)(seg_len / HF_HIT_SAMPLE) + 1;
    if (steps > 24) steps = 24;

    const float sp = sqrtf(p->vx * p->vx + p->vy * p->vy) + 1e-3f;
    const float dx = p->vx / sp, dy = p->vy / sp;
    bool consumed = false;
    // A round that has been turned away belongs to nobody. It keeps flying, it
    // hits the next thing in its path whatever side that thing is on, and once
    // in a while that is the ship that fired it — which is the reason to
    // simulate a ricochet instead of deleting the projectile and moving on.
    const bool wild = p->bounced > 0;

    // Strike craft. They are not hulls, so they are not in the spatial index,
    // and there are never many of them — so they get one segment test for the
    // whole tick instead of one per sample point. A round that meets an
    // aircraft is spent on it, which is also what makes a point-defence burst
    // a wall rather than a light show.
    if (b->strikes.live > 0) {
      const hf_strike_ctx sc = strike_ctx(b);
      // A flak shell bursts near an aircraft; nothing else does. This is the
      // one place the round's own weapon row changes what it does to what it
      // meets, and it is why the flak answers a wing and an autocannon does not.
      const float fuse = is_flak(p->weapon) ? HF_STRIKE_FLAK_FUSE : 0.0f;
      if (hf_strike_hit_by_round(&b->strikes, &sc, p->from_player != 0, p->px, p->py, p->x, p->y, p->radius,
                                 p->damage, fuse)) {
        if (p->pierce > 0) p->pierce--;
        else consumed = true;
      }
    }

    for (int s = 1; s <= steps && !consumed; s++) {
      const float t = (float)s / (float)steps;
      const float sx = p->px + seg_x * t;
      const float sy = p->py + seg_y * t;

      // `wild` is a round that has already bounced: it is nobody's any more,
      // so it tests the player even if the player fired it.
      if (!p->from_player || wild) {
        hf_hit_result ph;
        if (apply_hit(b, ren, &b->player, true, sx, sy, p->damage, dx, dy, pen_for_projectile(p->kind), HF_HIT_REACH,
                      &ph)) {
          if (p->blast > 0.0f) apply_blast(b, ren, sx, sy, p->blast, p->damage, true);
          // A round a player fired coming back at them is a story; letting it
          // bounce a second time off their own hull is a joke at their expense.
          if (wild) p->bounced = 2;
          consumed = true;
        }
        if (!p->from_player && !wild) continue;
        if (consumed) break;
      }

      const int n = hf_spatial_query(&b->hash, sx, sy, p->radius + 90.0f, b->query_buf, b->query_cap);
      for (int k = 0; k < n; k++) {
        hf_enemy *e = &b->enemies.items[b->query_buf[k]];
        if (!e->alive || e->ship.destroyed) continue;
        if (!hf_ship_hit_test(&e->ship, sx, sy, p->radius)) continue;

        hf_hit_result eh;
        const bool landed = apply_hit(b, ren, &e->ship, false, sx, sy, p->damage, dx, dy,
                                      pen_for_projectile(p->kind), HF_HIT_REACH, &eh);
        // What the round was carrying, where it landed. The first two mods
        // changed the round itself (see hf_weapon_fire); these three are about
        // the impact, and they are applied once per hit rather than per tick of
        // contact — a round that ignites a module every frame it overlaps would
        // set the whole ship alight.
        if (landed && p->mods != 0) {
          const uint8_t inc = HF_WMOD_LEVEL(p->mods, HF_WMOD_INCENDIARY);
          const uint8_t shr = HF_WMOD_LEVEL(p->mods, HF_WMOD_SHRAPNEL);
          const uint8_t arc = HF_WMOD_LEVEL(p->mods, HF_WMOD_ELECTRIC);
          if (inc) hf_ship_ignite_at(&e->ship, sx, sy, 0.18f + 0.12f * (float)inc);
          if (shr) hf_ship_shrapnel_at(&e->ship, ren, sx, sy, 3.0f + 2.5f * (float)shr);
          if (arc) hf_ship_arc_at(&e->ship, ren, sx, sy, 2.0f + 2.0f * (float)arc);
        }
        if (!landed) {
          // Nothing here: keep sweeping past it.
          p->px = sx + dx * 12.0f;
          p->py = sy + dy * 12.0f;
          break;
        }

        if (eh.stopped == HF_STOP_RICOCHET && p->bounced < 2) {
          // Turn the round around and leave it in the air. The remaining
          // samples of this sweep are abandoned: the segment was traced along
          // the old heading, and finishing it would walk the round *through*
          // the plate it just bounced off.
          p->vx = eh.refl_x * sp;
          p->vy = eh.refl_y * sp;
          p->x = sx;
          p->y = sy;
          p->px = sx + eh.refl_x * 10.0f;
          p->py = sy + eh.refl_y * 10.0f;
          p->bounced++;
          // A deflected round is a spent round: less bite, and a short life so
          // the sky does not fill up with them.
          p->damage *= 0.65f;
          if (p->life > 1.4f) p->life = 1.4f;
          consumed = true;
          break;
        }

        if (p->blast > 0.0f) apply_blast(b, ren, sx, sy, p->blast, p->damage * 0.8f, false);

        if (p->pierce > 0) {
          p->pierce--;
          // Move the round's own start past the hull it just went through, so
          // the rest of this sweep cannot hit the same ship twice.
          p->px = sx + dx * 12.0f;
          p->py = sy + dy * 12.0f;
        } else {
          consumed = true;
        }
        break;
      }
    }
    if (consumed) p->alive = false;
  }
}

// Sweeps up the dead: an enemy whose cores are gone is finished, and its slot
// goes back to the pool. The wreckage it left stays in the world.
static void reap_enemies(hf_battle *b, SDL_Renderer *ren) {
  for (int i = 0; i < HF_ENEMY_MAX; i++) {
    hf_enemy *e = &b->enemies.items[i];
    if (!e->alive || !e->ship.destroyed) continue;

    // Salvage comes off the wreck, not out of thin air: the pieces a ship
    // comes apart into are the pieces the player then collects.
    {
      const float value = e->xp;
      // More pieces, each worth less: the drop is what tells a player that a
      // kill paid, and one lump per frigate reads as scenery rather than as
      // something to go and get.
      int pieces = 1 + (int)(value / 4.0f);
      if (pieces > 9) pieces = 9;
      hf_loot_kind kind = HF_LOOT_SCRAP;
      if (e->tier == HF_TIER_BOSS) kind = HF_LOOT_CORE;
      else if (e->tier == HF_TIER_ELITE) kind = HF_LOOT_CORE;
      else if (e->ship.design->size >= HF_SIZE_DESTROYER) kind = HF_LOOT_PART;
      hf_loot_drop(&b->loot, &b->rng, e->ship.x, e->ship.y, value, kind, pieces);
    }

    // A chest, before the wreck is cleared: elites sometimes, bosses always.
    // The elite chance is where luck earns its slot — at no luck roughly one
    // elite in six pays out, at full luck better than one in two.
    {
      const bool boss = e->tier == HF_TIER_BOSS;
      const float chance = boss ? 1.0f : 0.16f + b->stats.luck * 1.4f;
      if (boss || hf_rng_chance(&b->rng, chance)) {
        const int rolls = boss ? 3 : (1 + (hf_rng_f(&b->rng) < b->stats.luck * 0.8f ? 1 : 0));
        hf_chest_drop(&b->chests, &b->rng, e->ship.x, e->ship.y, rolls);
      }
    }

    if (e->tier == HF_TIER_BOSS) {
      // A boss coming apart is the payoff for the whole phase, and the run's
      // only growth moment: the player's hull goes up a class.
      hf_fx_blast(&b->fx, &b->fx_rng, e->ship.x, e->ship.y, 90.0f, 5);
      b->shake = 1.0f;
      b->flash = 1.0f;
      b->bosses_killed++;
      if (b->boss_enemy == i) b->boss_enemy = -1;
      hf_battle_grow_player(b, ren);

      // A large hull going up moves the battlefield.
      {
        const hf_size_class sz = e->ship.design->size;
        if (sz >= HF_SIZE_CRUISER) {
          const float r = 260.0f + 90.0f * (float)(sz - HF_SIZE_CRUISER) + (e->tier == HF_TIER_BOSS ? 180.0f : 0.0f);
          hf_battle_raise_shockwave(b, e->ship.x, e->ship.y, r, 40.0f + 30.0f * (float)(sz - HF_SIZE_CRUISER) +
                                                          (e->tier == HF_TIER_BOSS ? 60.0f : 0.0f),
                          e->ship.design->material == HF_MAT_FLESH);
          b->shake = fmaxf(b->shake, 1.0f);
        }
      }
    }

    hf_ship_detach(&e->ship);
    memset(e, 0, sizeof *e);
    b->enemies.live--;
    b->enemies.killed++;
    b->kills++;
  }
}

bool hf_battle_design_allowed(const hf_level_def *lvl, const hf_ship_design *d) {
  if (!lvl) return true;
  bool listed = false;
  for (int f = 0; f < lvl->n_factions; f++) {
    if (lvl->factions[f] == (int)d->faction) {
      listed = true;
      break;
    }
  }
  if (!listed) return false;
  // The living divide is a second, separate promise: a level is about grown
  // things or about crews, and its own list is checked against that by the
  // self-test rather than here.
  return hf_faction_is_living(d->faction) == lvl->organic;
}

// Picks a design that fits the level and the phase.
//
// The level table says which factions spawn where, and until now nothing read
// it: the pool was filtered only by the living/built flag, so levels one and
// two fielded the same five factions and differed only in how big the hulls
// were allowed to get. A level called THE SCAVENGERS has to be pirates, and
// one called THE FAITHFUL has to be the faithful, or the names are decoration.
// The roster index of the n-th drawn hull of a size class, or -1.
//
// A drawn hull's design index is its position in the artwork plus `art_start`,
// because that is the order the roster was built in. Asking the artwork and
// adding the offset is the only way to name a drawn ship from a table that must
// not know any indices: the level table says "a capital", not "design 29".
static int drawn_design_of_class(const hf_battle *b, int size, int nth) {
  if (!b || b->art_start < 0) return -1;
  const int a = hf_hull_art_of_class(&b->art, size, nth);
  if (a < 0) return -1;
  const int d = b->art_start + a;
  return d < b->n_designs ? d : -1;
}

static int pick_design(hf_battle *b, int max_size) {
  int candidates[HF_BATTLE_DESIGNS];
  int n = 0;

  // One hull, on demand, for measurement.
  //
  // A level's enemies are drawn from everything its faction owns below a size,
  // which is right for a game and useless for a test: "does the destroyer's
  // broadside read as heavy" is a question about one hull, and a run that shows
  // it one time in six spends five sixths of its frames on somebody else. So
  // `HF_TEST_HULL=FR-01_MULTI_ROLE` pins the roster to that drawing — the name
  // is the drawing's own file name — and every enemy that is allowed to be that
  // size comes out of it.
  //
  // It ignores the size ceiling, and that is the point of it: a level opens with
  // fighters and works up, so a pin that respected the ceiling would put the
  // hull being measured in front of the player some time after the first minute
  // — and the frame being looked at is taken at twenty seconds. The ceiling
  // exists to pace a game, and this switch exists to take a measurement.
  //
  // A name that is not in the roster changes nothing at all, which is why the
  // harness counts what actually flew.
  {
    const char *want = getenv("HF_TEST_HULL");
    if (want && want[0]) {
      for (int i = 0; i < b->n_designs; i++) {
        if (!b->designs[i].name || strcmp(b->designs[i].name, want) != 0) continue;
        return i;
      }
    }
  }

  // The artwork first, and only if there is none does the generated roster get
  // a turn.
  //
  // This is what "keep your hulls in the tree but do not use them" means,
  // written as a rule rather than as a filter: level one's faction is the
  // pirate one, and the generated roster still holds a pirate fighter, frigate
  // and destroyer from before the drawings existed. Filtering by faction let
  // all three keep flying — measured at tick 11400, thirteen of the level's
  // thirty-four enemies were procedural hulls, thirty-eight per cent of the
  // level not being the art it was drawn for.
  //
  // Not a deletion: a level whose faction has no artwork still gets the whole
  // generated roster, which is every level but this one.
  const bool have_art = b->art_start >= 0;
  const int art_lo = have_art ? b->art_start : 0;
  const int art_hi = have_art ? HF_BOSS_DESIGN_BASE : 0;
  const int gen_lo = 0;
  const int gen_hi = have_art ? b->art_start : HF_BOSS_DESIGN_BASE;

  for (int pass = 0; pass < 2 && n == 0; pass++) {
    const int lo = pass == 0 ? art_lo : gen_lo;
    const int hi = pass == 0 ? art_hi : gen_hi;
    for (int i = lo; i < hi; i++) {
      if ((int)b->designs[i].size > max_size) continue;
      if (!hf_battle_design_allowed(b->level_def, &b->designs[i])) continue;
      candidates[n++] = i;
    }
  }
  if (n == 0) {
    // Nothing in this level's roster fits. Rather than spawn nothing at all,
    // fall back to anything of the right size: a silent level is a worse
    // failure than an out-of-place ship.
    for (int i = 0; i < HF_BOSS_DESIGN_BASE; i++) {
      if ((int)b->designs[i].size <= max_size) candidates[n++] = i;
    }
  }
  if (n == 0) return 0;

  // Two draws, take the lighter: a triangular distribution towards fighters
  // without making heavies impossible.
  const int a = candidates[hf_rng_int(&b->rng, 0, n - 1)];
  const int c = candidates[hf_rng_int(&b->rng, 0, n - 1)];
  return b->designs[a].size <= b->designs[c].size ? a : c;
}

// A named hull for an elite, if one fits the phase.
//
// Deliberately not a full-table search for the biggest ship available: an
// elite is meant to be a hull the player already knows, promoted, and one that
// outclassed the phase's ceiling would be a boss arriving early. So the
// candidates are the named hulls at or below the ceiling that are on the right
// side of the living divide, and among those the choice is a draw from the
// run's own stream.
static bool pick_named_elite(hf_battle *b, int max_size, int *out) {
  int candidates[HF_NAMED_MAX];
  int n = 0;
  for (int i = 0; i < HF_NAMED_HULLS_N && n < HF_NAMED_MAX; i++) {
    const hf_named_hull *h = &HF_NAMED_HULLS[i];
    if (!h->elite) continue;
    if ((int)h->size > max_size) continue;
    if (hf_faction_is_living((hf_faction)h->faction) != b->organic_level) continue;
    const int idx = HF_NAMED_DESIGN_BASE + i;
    if (idx >= b->n_designs || !b->designs[idx].sprite) continue;
    candidates[n++] = idx;
  }
  if (n == 0) return false;
  *out = candidates[hf_rng_int(&b->rng, 0, n - 1)];
  return true;
}

// Turns a freshly claimed enemy into an elite: the same hull, made dangerous,
// and worth more when it dies.
static void make_elite(hf_enemy *e, float power) {
  e->tier = HF_TIER_ELITE;
  hf_ship_scale(&e->ship, 2.4f * power, 2.2f * power, 2.2f * power);
  e->speed *= 1.12f;
  e->shot_damage *= 1.4f;
  e->contact_dps *= 1.4f;
  e->xp *= 4.0f;
  e->max_hull = (float)e->ship.design->n_mods;
}

// The size ladder the player climbs. Five classes and four rungs: the run
// starts in a fighter and ends in a capital, and every boss is one step.
static hf_size_class growth_size(int step) {
  static const hf_size_class LADDER[5] = {HF_SIZE_FIGHTER, HF_SIZE_FRIGATE, HF_SIZE_DESTROYER, HF_SIZE_CRUISER,
                                          HF_SIZE_CAPITAL};
  if (step < 0) step = 0;
  if (step > 4) step = 4;
  return LADDER[step];
}

// Rebuilds the player's hull one class larger, keeping the weapons and the
// build.
//
// The hull is regenerated rather than scaled: half the reward is that the
// silhouette changes, and a stretched frigate would look like a bug. The new
// ship arrives at full health because it is a prize, not a repair.
void hf_battle_grow_player(hf_battle *b, SDL_Renderer *ren) {
  if (b->growth_step >= 4) return;

  const hf_faction fac = b->player_design.faction;
  hf_ship_design bigger;
  if (!hf_ship_generate(&bigger, ren, &b->rng, fac, growth_size(b->growth_step + 1))) return;

  const float px = b->player.x, py = b->player.y, pr = b->player.rot;
  const float pvx = b->player.vx, pvy = b->player.vy;

  hf_ship_design_free(&b->player_design);
  b->player_design = bigger;
  b->growth_step++;

  hf_ship_attach(&b->player, &b->player_design, px, py, pr);
  b->player.vx = pvx;
  b->player.vy = pvy;

  // The carrier's bonuses and the run's passives still apply to the new hull;
  // they are characteristics of the player, not of the old ship.
  const float mul = b->stats.module_mul * b->bonus.module_mul;
  hf_ship_scale(&b->player, mul, b->stats.shield_mul * b->bonus.shield_mul,
                b->stats.armor_mul * b->bonus.armor_mul);

  b->growth_flash = 1.0f;
  b->shake = fmaxf(b->shake, 0.5f);
  hf_fx_blast(&b->fx, &b->fx_rng, px, py, 46.0f, 2);
  hf_snd_play(HF_SND_LEVEL_UP);
}

// Spawns the boss of a phase, with its escort.
static void spawn_boss(hf_battle *b, SDL_Renderer *ren, int boss_slot) {
  const hf_level_boss *slot = hf_level_boss_at(b->level_def, boss_slot);
  if (!slot) return;
  if (slot->roster < 0 || slot->roster >= HF_BOSSES_N) return;
  const hf_boss_def *def = &HF_BOSSES[slot->roster];
  int design = slot->art_size >= 0 ? drawn_design_of_class(b, slot->art_size, slot->art_nth) : -1;
  if (design < 0) design = HF_BOSS_DESIGN_BASE + slot->roster;
  if (design >= b->n_designs) return;

  const float power = b->phase_power;
  hf_enemy *e = hf_battle_spawn_enemy(b, ren, design, 900.0f);
  if (!e) return;

  e->tier = HF_TIER_BOSS;
  e->boss_index = (uint8_t)slot->roster;
  hf_ship_scale(&e->ship, def->hp_mul * slot->hp_mul * power, def->shield_mul * power, def->shield_mul * power);
  e->shot_damage *= def->damage_mul;
  e->contact_dps *= def->damage_mul;
  e->fire_rate = fmaxf(0.35f, e->fire_rate / def->damage_mul);
  e->speed *= 0.85f;
  e->turn_rate *= 0.7f;
  e->xp *= 40.0f;
  e->max_hull = (float)e->ship.design->n_mods;

  b->boss_enemy = (int)(e - b->enemies.items);

  // Escorts, so a boss is a fight rather than a duel.
  for (int i = 0; i < slot->escorts; i++) {
    const int d = pick_design(b, HF_SIZE_FRIGATE);
    hf_enemy *esc = hf_battle_spawn_enemy(b, ren, d, hf_rng_range(&b->rng, 700.0f, 1150.0f));
    if (esc) {
      hf_ship_scale(&esc->ship, power, power, power);
      esc->max_hull = (float)esc->ship.design->n_mods;
    }
  }
  b->shake = fmaxf(b->shake, 0.8f);
  b->flash = fmaxf(b->flash, 0.55f);
  hf_snd_play(HF_SND_BOSS_ARRIVE);
}

static void spawn_wave(hf_battle *b, SDL_Renderer *ren) {
  if (!b->spawn_enabled) return;

  const hf_wave_phase *phase = hf_wave_phase_at(b->level_def, b->level_time);
  if (!phase) return;
  b->phase_name = phase->name;
  b->phase_power = hf_wave_power(b->run_time);

  // A boss lands once, when its phase begins, and the build-up to it is the
  // point: the population drops, the player gets a moment to breathe, and
  // then something enormous arrives.
  if (phase->boss >= 0 && phase->boss > b->boss_phase_seen) {
    b->boss_phase_seen = phase->boss;
    spawn_boss(b, ren, phase->boss);
  }

  // How far into the level this is, 0..1. The field is not filled to the
  // phase's ceiling on the first tick any more: it opens with a couple of
  // contacts, and the pressure comes up over the first minute and a half. The
  // ceiling in the table is unchanged — what changed is how fast the level
  // climbs to it, which is the difference between a wave that arrives and a
  // wave that accumulates.
  const float ramp = fminf(1.0f, b->level_time / HF_WAVE_RAMP_SECONDS);
  const int pop_now = 1 + (int)((float)(phase->pop - 1) * (0.35f + 0.65f * ramp));
  if (b->enemies.live >= pop_now) return;
  if (b->spawn_cd > 0) {
    b->spawn_cd--;
    return;
  }
  // Clusters are smaller early and come slightly further apart.
  b->spawn_cd = (int)(phase->interval * (1.45f - 0.45f * ramp) * HF_TICK_HZ);

  const int group_max = 1 + (int)(3.4f * ramp);
  const int group = 1 + hf_rng_int(&b->rng, 0, group_max);
  for (int i = 0; i < group && b->enemies.live < pop_now; i++) {
    int idx = pick_design(b, phase->max_size);
    // The elite roll happens before the spawn now, because the hull has to be
    // chosen before the enemy exists: swapping a live enemy's design would
    // mean detaching a ship mid-flight to change its sprite.
    const bool elite = phase->elite_pct > 0 && hf_rng_int(&b->rng, 0, 99) < phase->elite_pct;
    if (elite) {
      int named = -1;
      if (pick_named_elite(b, phase->max_size, &named)) idx = named;
    }
    const float radius = hf_rng_range(&b->rng, HF_SPAWN_RING_MIN, HF_SPAWN_RING_MAX);
    hf_enemy *e = hf_battle_spawn_enemy(b, ren, idx, radius);
    if (!e) continue;

    // Scaling is applied to every spawn, so the curve keeps rising inside a
    // phase and not only at its boundaries. It starts *below* the phase's own
    // power and climbs to it over the level's ramp: with one starting gun the
    // player needs the first contacts to be killable, and a level that opens at
    // its full weight while the player is still one gun deep is a level that
    // opens by killing them.
    // Measured, not guessed: at 0.72 the swarm bot fought three seeds of the
    // first level and killed nothing at all before dying at 22.8s — one starting
    // gun against hulls at nearly full durability is not a hard opening, it is an
    // impossible one. 0.45 puts a first-level fighter inside what one gun can
    // chew through, and the ramp carries it back to the phase's own power.
    // 0.35 to 1.0 over the level's ramp. Measured at 0.45 the first level was
    // still a wall: one starting gun needs the opening contacts to be hulls it
    // can actually open, and the ramp is what makes the level hard later rather
    // than immediately.
    const float warmup = HF_WAVE_OPENING_POWER + (1.0f - HF_WAVE_OPENING_POWER) * ramp;
    const float power = b->phase_power * warmup;
    hf_ship_scale(&e->ship, power, power, power);
    e->shot_damage *= power;
    e->contact_dps *= power;
    e->max_hull = (float)e->ship.design->n_mods;

    if (elite) {
      make_elite(e, power);
      b->elites_spawned++;
    }
  }
}

void hf_battle_tick(hf_battle *b, SDL_Renderer *ren, float dt) {
  // The card screen stops the world. That pause is the genre's punctuation:
  // the fight halts, the player reads three lines and makes one decision, and
  // the fight resumes. Nothing else in the run works that way, which is why it
  // is worth the interruption.
  // The chest screen stops the world for the same reason the card screen does,
  // and it stops it while the player is looking at it rather than before.
  if (b->opening) {
    tick_chest_screen(b, dt);

    // A headless run resolves its own chests, the same way it picks its own
    // cards: from a rule rather than from a person, and deterministically, so
    // the same seed still produces the same run. Without this the run simply
    // stops at the first chest and every long test measures the pause instead
    // of the game.
    if (!b->interactive) {
      if (b->open_choosing) {
        hf_battle_place_weapon(b, bot_mount_choice(b));
      } else if (b->open_done) {
        hf_battle_confirm_chest(b, 0);
      }
    }

    hf_fx_tick(&b->fx, dt);
    return;
  }

  // The mount picker with no chest behind it: a level-up card handed the player
  // a weapon. It stops the world exactly as the other two screens do — the
  // weapon that arrives from a card used to be installed without asking and
  // without a pause, which is half of why the picker looked broken.
  if (b->open_choosing) {
    if (!b->interactive) hf_battle_place_weapon(b, bot_mount_choice(b));
    hf_fx_tick(&b->fx, dt);
    return;
  }

  if (b->choosing) {
    if (!b->progression) {
      // No cards in this run: the level is taken and the offer is dropped.
      b->choosing = false;
      return;
    }
    if (b->interactive) return; // waiting on a person
    // A headless run picks from its own seeded stream, so the same seed still
    // produces the same run and the same build.
    //
    // HF_NO_CARDS refuses every card. It exists to answer the one balance
    // question the other bots cannot: whether the build matters at all. A run
    // that survives without taking a single upgrade is a run where the choices
    // are decoration.
    static int no_cards = -1;
    if (no_cards < 0) {
      const char *e = SDL_getenv("HF_NO_CARDS");
      no_cards = (e && e[0] == '1') ? 1 : 0;
    }
    int guard = 0;
    while (b->choosing && guard++ < 64) {
      if (no_cards) {
        // Decline it. The level is still gained and still counted; the upgrade
        // is what is refused.
        b->choosing = false;
        continue;
      }
      // A bot has no build to spend a mod on: pointing one at a gun is a decision
      // about what the *fit* is for, and the bot's fit is whatever the cards
      // happened to hand it.
      //
      // The pick stays random over the three offers, exactly as it was before
      // mods existed. A bot that refused mod cards outright was tried and
      // measured: it moved the duel bot's build enough that no capital broke up
      // in twelve runs any more (the fuse guard in hf_bridge_check), which is a
      // statement about the bot rather than about the mods. HF_BOT_MODS=1 forces
      // the other extreme — a run that takes every mod it is offered — which is
      // how the mods themselves get measured.
      static int bot_mods = -1;
      if (bot_mods < 0) {
        const char *e = SDL_getenv("HF_BOT_MODS");
        bot_mods = (e && e[0] == '1') ? 1 : 0;
      }
      int pick = hf_rng_int(&b->rng, 0, HF_CARD_CHOICES - 1);
      if (bot_mods) {
        for (int i = 0; i < HF_CARD_CHOICES; i++) {
          if (b->cards[i].kind == HF_CARD_WEAPON_MOD) {
            pick = i;
            break;
          }
        }
      }
      hf_battle_choose(b, pick);
    }
  }

  b->tick++;
  b->time += dt;

  // A bench hook, not a feature: two entry points that seed the same run
  // stopped agreeing, and the only way to tell a real divergence from chaos is
  // to see the first tick they differ on. Prints a line every HF_DBG_TICK ticks.
  {
    static int dbg_every = -2;
    if (dbg_every == -2) {
      const char *v = getenv("HF_DBG_TICK");
      dbg_every = v ? atoi(v) : 0;
    }
    if (dbg_every > 0 && (int)b->tick % dbg_every == 0) {
      fprintf(stderr, "tick s%llu b%s %5d  player %9.3f %9.3f  hull %3d  live %3d  kills %3llu  shots %3d  rng %016llx\n",
              (unsigned long long)b->seed, b->bot, (int)b->tick, (double)b->player.x, (double)b->player.y, b->player.n_alive, b->enemies.live,
              (unsigned long long)b->kills, b->shots.live, (unsigned long long)b->rng.state);
    }
  }

  // Two ways for a run to end, and both have to be real or the only way to
  // finish is to die.
  if (b->outcome == HF_RUN_ACTIVE) {
    if (b->player.destroyed) {
      b->outcome = HF_RUN_DEAD;
    } else if (b->run_time >= hf_run_length()) {
      b->outcome = HF_RUN_WON;
    }
    if (b->outcome != HF_RUN_ACTIVE) {
      b->outcome_at = b->run_time;
      b->n_drones = 0;
      // Aircraft too. A run that has ended is over: a wing still bombing the
      // wreck of the player's killer would keep the kill count climbing past the
      // moment the summary is describing.
      hf_strike_pool_init(&b->strikes);
      b->spawn_enabled = false;
      b->shake = fmaxf(b->shake, b->outcome == HF_RUN_WON ? 0.0f : 0.9f);
      if (b->outcome == HF_RUN_WON) b->flash = 0.7f;
    }
  }
  if (b->outcome != HF_RUN_ACTIVE) {
    // Wreckage and fire are still simulated — the last seconds of a run should
    // look like something — but nothing spawns, nothing shoots, and the
    // summary screen eases in over the top.
    if (b->outcome_fade < 1.0f) b->outcome_fade = fminf(1.0f, b->outcome_fade + dt * 0.8f);
    hf_debris_tick(&b->debris, &b->fx, dt, &b->fx_rng);
    hf_fx_tick(&b->fx, dt);
    if (b->shake > 0.0f) b->shake = fmaxf(0.0f, b->shake - dt * 2.0f);
    if (b->flash > 0.0f) b->flash = fmaxf(0.0f, b->flash - dt * 2.4f);
    return;
  }

  b->run_time += dt;
  if (!b->player.destroyed) b->survived_time = b->run_time;

  // Which level, and how far into it. Recomputed rather than stepped, so the
  // level can never drift out of step with the clock.
  {
    const int prev_level = b->level_index;
    b->level_def = hf_level_at(b->run_time, &b->level_index, &b->level_time);
    b->organic_level = b->level_def->organic;
    if (b->level_index != prev_level) {
      // A new level is a hard reset of the field: the previous level's enemies
      // do not belong in this one, and leaving them drifting would blur the
      // only structural break the run has.
      for (int i = 0; i < HF_ENEMY_MAX; i++) {
        hf_enemy *e = &b->enemies.items[i];
        if (!e->alive) continue;
        if (e->tier == HF_TIER_BOSS) continue; // a boss does not simply leave
        hf_ship_detach(&e->ship);
        memset(e, 0, sizeof *e);
        b->enemies.live--;
      }
      b->boss_phase_seen = -1;
      b->level_banner = 1.0f;
      b->flash = fmaxf(b->flash, 0.6f);
      hf_snd_play(HF_SND_BOSS_ARRIVE);
    }
  }

  bot_input(b);
  tick_player(b, ren, dt);

  // Hulls first push each other out of the way, then each one flies. Doing it
  // before the loop means a ship integrates from where it was actually put,
  // rather than being teleported after the fact.
  hf_enemy_separate(&b->enemies, dt);

  // Enemies move first, then the index is rebuilt, then everything that needs
  // to find an enemy queries it.
  hf_spatial_clear(&b->hash);
  for (int i = 0; i < HF_ENEMY_MAX; i++) {
    hf_enemy *e = &b->enemies.items[i];
    if (!e->alive) continue;
    hf_enemy_tick(e, dt, &b->player, &b->shots, &b->rng);
    // Wounded hulls smoke, and a hull whose structure has gone finishes coming
    // apart here rather than waiting to be shot again.
    tick_ship_damage(b, ren, &e->ship, false, dt);
    // Big hulls regenerate; a fighter's shield is a one-off buffer. This is
    // also what keeps the bubble on screen rare enough to mean something.
    if (e->ship.design && e->ship.design->size >= HF_SIZE_DESTROYER) {
      hf_ship_tick_shield(&e->ship, dt, 4.0f);
    }
    hf_spatial_insert(&b->hash, i, e->ship.x, e->ship.y);
  }
  // The index is built, so it is safe to ask who is nearest.

  // Contact damage: ramming is a real threat from the seeker types.
  //
  // Cooldown per enemy, not per tick. Applying it per tick meant the damage a
  // swarm dealt was proportional to how many hulls happened to overlap the
  // player on one frame — ten of them touching at once simply deleted the ship,
  // and no amount of good flying could survive a crowd. A cooldown bounds each
  // enemy's contribution, so contact becomes a steady tax instead of a
  // one-frame execution.
  const float ram_interval = 0.62f;
  for (int i = 0; i < HF_ENEMY_MAX; i++) {
    hf_enemy *e = &b->enemies.items[i];
    if (!e->alive || e->ship.destroyed || e->contact_dps <= 0.0f) continue;
    if (e->contact_cd > 0.0f) e->contact_cd -= dt;
    const float dx = e->ship.x - b->player.x, dy = e->ship.y - b->player.y;
    const float reach = e->ship.design->length * 0.42f + 20.0f;
    if (dx * dx + dy * dy > reach * reach) continue;
    if (e->contact_cd > 0.0f) continue;
    e->contact_cd = ram_interval;
    const float d = sqrtf(dx * dx + dy * dy) + 1e-3f;
    apply_hit(b, ren, &b->player, true, b->player.x + dx / d * 6.0f, b->player.y + dy / d * 6.0f,
              e->contact_dps * ram_interval, -dx / d, -dy / d, HF_PEN_HEAVY, HF_HIT_REACH, NULL);
  }

  // Strike craft, before the guns. A wing flies, picks its fight and shoots;
  // what it shoots goes into the same projectile pool as everything else, so
  // there is no second collision path and no second definition of a hit.
  //
  // Launches are checked first and from the live hulls, which is what makes a
  // wrecked hangar stop the aircraft rather than merely stop replacing them.
  {
    const hf_strike_ctx sc = strike_ctx(b);
    hf_strike_launch_tick(&b->strikes, &sc, dt);
    hf_strike_tick(&b->strikes, &sc, dt);
    // And the turrets a large hull mounts for itself, which have no weapon slot
    // to live in: one pass over the enemy list, not a line in the enemy loop.
    hf_strike_pd_tick(&b->strikes, &sc, dt);
  }

  tick_weapons(b, ren, dt);
  steer_projectiles(b, dt);
  hf_proj_tick(&b->shots, &b->fx, &b->fx_rng, dt);
  resolve_collisions(b, ren);

  reap_enemies(b, ren);
  spawn_wave(b, ren);

  // Chests on the field, and the one under the player.
  {
    const int touched = hf_chest_tick(&b->chests, dt, b->player.x, b->player.y, 42.0f);
    if (touched >= 0) hf_battle_open_chest(b, touched);
  }

  tick_drones(b, ren, dt);

  // Salvage, and the experience it carries.
  {
    const float gained = hf_loot_tick(&b->loot, dt, b->player.x, b->player.y, b->pickup_radius, 32.0f, &b->rng);
    if (gained > 0.0f) {
      // One blip per tick no matter how much was swept up: a magnet pulling in
      // twenty pieces should sound like a pickup, not like a machine gun.
      if (b->tick % 2 == 0) hf_snd_play(HF_SND_PICKUP);
      // Scrap for the carrier, banked when the run ends. It is not experience:
      // see the note in apply_hit.
      b->salvage += (uint64_t)gained;
    }
  }

  for (int i = 0; i < HF_SHOTFX_MAX; i++) {
    hf_shotfx *f = &b->shotfx[i];
    if (!f->alive) continue;
    f->life -= dt;
    if (f->life <= 0.0f) f->alive = false;
  }

  tick_shockwaves(b, ren, dt);
  hf_debris_tick(&b->debris, &b->fx, dt, &b->fx_rng);
  hf_fx_tick(&b->fx, dt);

  // Camera trails the player, which is most of what makes the ship feel like
  // it has mass when it changes direction.
  {
    const float k = 1.0f - powf(0.02f, dt);
    b->cam_x += (b->player.x - b->cam_x) * k;
    b->cam_y += (b->player.y - b->cam_y) * k;
  }
  if (b->shake > 0.0f) b->shake = fmaxf(0.0f, b->shake - dt * 2.0f);
  if (b->flash > 0.0f) b->flash = fmaxf(0.0f, b->flash - dt * 2.4f);
  if (b->level_banner > 0.0f) b->level_banner = fmaxf(0.0f, b->level_banner - dt * 0.32f);
  if (b->growth_flash > 0.0f) b->growth_flash = fmaxf(0.0f, b->growth_flash - dt * 0.5f);

  // Shields come back; armour and hull never do. A run has to end, and the
  // shield is the only pool that is a resource rather than a countdown.
  if (!b->player.destroyed) {
    tick_ship_damage(b, ren, &b->player, true, dt);
    hf_ship_tick_shield(&b->player, dt, HF_PLAYER_SHIELD_REGEN);
  }
}

// ── staging a scene, for looking at ──────────────────────────────────────────
//
// One round of every look the weapon table can produce, laid out so a single
// frame shows all of them.
//
// Six styles and three kind-fallbacks live in the renderer, and a battle frame
// shows whichever two or three the run happened to roll, at whatever moment
// they happened to be in flight. Comparing two renderers on that is guesswork:
// a missing branch and a difference of opinion look the same, and neither is
// visible in a frame where only two weapons are firing. Here every round is
// placed, aimed and spun, so both builds draw the same nine shapes and a wrong
// one is a wrong shape rather than a matter of what the fight was doing.
//
// The set comes from the weapon table rather than being listed by hand, and
// only the (style, kind) pairs that table actually produces. A look no weapon
// fires is not a look the game can show: drawing it here would test a branch
// nobody reaches while missing the one that regressed.
//
// It lives in the game layer rather than in the shot path because both
// renderers have to be able to stage it, and the only way to be sure they stage
// the same thing is for the simulation to put the rounds there.
int hf_battle_stage_weapon_styles(hf_battle *b) {
  b->spawn_enabled = false;
  hf_proj_pool_clear(&b->shots);

  bool seen[HF_PROJ_STYLE_COUNT][HF_PROJ_KIND_COUNT];
  memset(seen, 0, sizeof seen);

  int placed = 0;
  for (int w = 0; w < HF_WPN_COUNT && placed < HF_PROJ_STYLE_COUNT + HF_PROJ_KIND_COUNT; w++) {
    const hf_weapon_def *def = &HF_WEAPONS[w];
    if (def->style >= HF_PROJ_STYLE_COUNT || def->kind >= HF_PROJ_KIND_COUNT) continue;
    if (seen[def->style][def->kind]) continue;
    seen[def->style][def->kind] = true;

    // A fan in front of the player, each round travelling outward along its own
    // radius, so every style shows its streak and its head in the direction it
    // is actually going.
    const float a = -1.75f + (float)placed * 0.39f;
    const float r = 130.0f;

    hf_proj p;
    memset(&p, 0, sizeof p);
    p.x = b->player.x + cosf(a) * r;
    p.y = b->player.y + sinf(a) * r;
    // The trail, one tick behind, so a tracer has a length before the
    // simulation has run a tick in this frame.
    p.px = p.x - cosf(a) * 7.0f;
    p.py = p.y - sinf(a) * 7.0f;
    p.vx = cosf(a) * def->speed * 0.35f;
    p.vy = sinf(a) * def->speed * 0.35f;
    p.life = 60.0f; // long enough not to expire while the frame is being taken
    p.damage = def->damage;
    p.radius = def->radius;
    p.kind = def->kind;
    p.style = def->style;
    p.from_player = 1;
    p.target = -1;
    p.color = hf_rgb(def->rgb[0], def->rgb[1], def->rgb[2]);
    // Caught mid-cycle, and at a different phase for each round: three of the
    // styles animate off this, and a frame that catches them all at zero would
    // show three stills and prove nothing about the animation.
    p.spin = 0.4f + (float)placed * 1.15f;
    hf_proj_spawn(&b->shots, &p);
    placed++;
  }
  return placed;
}

// One explosion, placed and then aged to a chosen moment, for a screenshot.
//
// An explosion is a thing that happens over two seconds and a screenshot is one
// frame of it. Taking that frame by playing until a capital ship happens to die
// puts the picture at the mercy of the bot and the seed — the frame that gets
// captured is the one the run reached, not the one the effect has to be judged
// at — and the peak of a fireball is a fifth of a second wide. So the blast is
// placed at a known point and the particle pool is then stepped forward by
// exactly the age asked for, which makes `--blast 0.4` the same frame every
// time, on both renderers.
//
// It lives in the game layer for the same reason the weapon-style parade does:
// the two renderers have to be able to stage the same thing, and the only way
// to be sure they do is for the simulation to build it.
int hf_battle_stage_blast(hf_battle *b, float radius, int strength, float age) {
  b->spawn_enabled = false;
  hf_fx_init(&b->fx);

  // Just ahead of the ship rather than on top of it, so the fireball is not
  // hidden behind the hull it is meant to be bigger than.
  hf_fx_blast(&b->fx, &b->fx_rng, b->player.x + 150.0f, b->player.y - 60.0f, radius, strength);

  // Stepped at the simulation's own rate rather than in one jump, because drag
  // and growth are applied per tick and a single large dt would not be the same
  // explosion the game produces.
  const float dt = HF_TICK_DT;
  int steps = (int)(age / dt + 0.5f);
  if (steps < 0) steps = 0;
  if (steps > HF_TICK_HZ * 6) steps = HF_TICK_HZ * 6;
  for (int i = 0; i < steps; i++) hf_fx_tick(&b->fx, dt);

  return b->fx.live;
}
