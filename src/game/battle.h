// battle.h — the run itself.
//
// This is the layer that owns everything and decides the order of a tick. The
// order matters and is deliberate:
//
//   input -> player -> enemies -> rebuild the spatial index -> projectiles ->
//   collisions -> weapons -> debris and particles -> camera
//
// The index is rebuilt after the enemies have moved and before anything
// queries it, so nothing ever asks about a stale position. Weapons fire last
// so that a gun's cooldown and its target are both from the same tick the
// player is looking at.
//
// Everything is driven by the run seed and the tick counter. The interactive
// game and a headless `--shot` therefore run the same code down the same path,
// which is what makes a screenshot a test rather than a picture.
#ifndef HF_BATTLE_H
#define HF_BATTLE_H

// Seconds for a level to climb from an opening skirmish to its full wave. The
// ceiling itself is per phase in waves.c; this is only how fast it is reached.
#define HF_WAVE_RAMP_SECONDS 95.0f
// What a level's first contacts are worth, as a share of the phase's own power.
//
// One: a phase's own power, from the first contact. It was 0.35 while the
// starting kit was cut to a single gun — softer hulls were the compensation for
// a player who could not kill anything — and when that kit went back to three
// guns the compensation stayed behind. Measured, it was not subtle: the bot
// table went from 455 kills to 857, the idle bot from 10 to 112, because most of
// a level was being fought against hulls at a third of their durability. The
// ramp that the player asked for is in *how many* contacts arrive, not in how
// weak they are; this constant is shared with the tests so that a staged target
// is spawned the way the game spawns one.
#define HF_WAVE_OPENING_POWER 1.0f


#include "engine/core.h"
#include "engine/gfx.h"
#include "engine/spatial.h"
#include "game/damage.h"
#include "game/hull_art.h"
#include "game/debris.h"
#include "game/enemy.h"
#include "game/fx.h"
#include "game/meta.h"
#include "game/progress.h"
#include "game/waves.h"
#include "game/projectile.h"
#include "game/strike.h"
#include "game/weapons.h"

// How many distinct hulls the enemy roster is built from: five factions at
// three sizes each, then the four boss hulls, then the named hulls.
//
// The named hulls are in the table because an elite at the larger sizes is one
// of them: an elite that is a specific ship with its own silhouette is worth
// more to the player than a rolled hull with three times the hit points, and
// it costs nothing extra to bake nine more designs at load.
// Room for the generated roster, the drawn hulls that replace part of it, the
// bosses and the named elites. It was thirty-two, which left exactly eighteen
// for the six factions at three sizes each and no room at all for a drawing:
// widening it is what lets all twelve of the user's pirate hulls into the first
// level instead of the three the faction's own slots could hold.
#define HF_BATTLE_DESIGNS 48
// The rolled hulls stop here; the boss hulls are generated at this fixed base
// so that boss N always maps to design HF_BOSS_DESIGN_BASE + N.
//
// Three sizes for each of the six factions, and it has to be all six: the
// spawner filters this pool by whether a hull is living, and the swarm is the
// only living faction. At 15 — five factions' worth — the alien level found an
// empty candidate list and fell back to spawning whatever fitted by size, so
// level three fielded human hulls. The self-test now asks every level whether
// it can field what each of its phases asks for, which is the question that
// was never being asked.
//
// The budget still fits: 18 rolled, 4 boss, 9 named is 31 of the 32 slots.
// The generated roster is six factions by three sizes, eighteen. The drawn
// hulls go after it, and the bosses after them, so `pick_design` — which never
// looks past this — sees every one of the twelve as an ordinary enemy and the
// capitals among them are held back by the wave's own size ceiling rather than
// by not being in the table.
#define HF_BOSS_DESIGN_BASE 30
// And the named hulls at this one, so that named hull N is always
// HF_NAMED_DESIGN_BASE + N. Nothing picks them by index for ordinary spawns:
// `pick_design` never looks past HF_BOSS_DESIGN_BASE.
#define HF_NAMED_DESIGN_BASE (HF_BOSS_DESIGN_BASE + 4)
// Whether a rolled design may appear in a level at all: it has to be one of
// the level's factions, and it has to be on the right side of the living
// divide. The spawner and the roster test both ask this, so the rule cannot
// drift between what the game does and what the test believes.
bool hf_battle_design_allowed(const hf_level_def *lvl, const hf_ship_design *d);

#define HF_ENEMY_HASH_BUCKETS 2048
#define HF_SPATIAL_CELL 160.0f

// Debris budgeting. Every chunk that detaches needs its own texture cut out of
// the parent's artwork, which is by far the most expensive thing in the frame.
// Far-away wreckage is therefore demoted to particles: it is indistinguishable
// at that size, and it keeps texture churn proportional to what is on screen
// rather than to how much has died.
//
// One module is enough for a body, and it used to be two: "parts should fall off
// more often" was the report, and a single knocked-off module is exactly the
// part a player sees come away. Measured over 240 seconds of the kite bot: 183
// sections detached, 452 bodies; with one, the same run sheds more pieces, and
// the pool below is what keeps the cost bounded.
#define HF_DEBRIS_MIN_MODS 1
#define HF_DEBRIS_NEAR 900.0f

// A shockwave.
//
// When something large enough dies it pushes a ring outward that is not only
// decoration: it shoves hulls off their line, kills light ships outright, and
// sweeps incoming fire out of the air. That turns a big kill into a tactical
// event — the moment a dreadnought goes up is the moment to stop running.
// Experience per point of damage the player does to a hostile hull.
//
// The rate is calibrated so that *chewing a hull down* pays about what killing
// it used to. A frigate's wreck shed 7.5 experience; killing one with these guns
// costs about six hundred points of damage that the target's armour, shields and
// geometry actually let through — measured, not assumed: two hundred and six
// shells from Filia's own turret cost a capital sixteen hundred, and a frigate is
// a third of that. Six hundred into 7.5 is where the 0.012 comes from.
//
// The difference from the old economy is *when* it is paid — over the fight
// rather than at the end of it — which is the whole point: a gun that bites but
// does not finish still teaches the crew something.
#define HF_XP_PER_DAMAGE 0.012f

#define HF_SHOCK_MAX 16

typedef struct {
  bool alive;
  float x, y;
  float radius;
  float prev_radius; // for the swept test: a ring hits each thing once
  float max_radius;
  float speed;
  float damage;
  float push;
  float life, life_max;
  bool flesh;
} hf_shock;

// Orbiting escorts from the drone bay.
#define HF_DRONE_MAX 8
typedef struct {
  bool alive;
  float angle;
  float cd;
  float radius;
  float speed;
} hf_drone;

// Short-lived visuals for weapons that are not projectiles: a beam that was
// traced for one instant, or an arc that jumped between hulls. They exist to
// be drawn, and are gone in a fraction of a second.
#define HF_SHOTFX_MAX 96
typedef enum { HF_SHOTFX_BEAM = 0, HF_SHOTFX_ARC } hf_shotfx_kind;
typedef struct {
  bool alive;
  float x0, y0, x1, y1;
  float life, life_max;
  float width;
  uint8_t kind;
  SDL_FColor color;
} hf_shotfx;

// How a run ended. A roguelite needs both endings to be real: surviving the
// full length has to be a win, or the only way to finish is to die.
typedef enum {
  HF_RUN_ACTIVE = 0,
  HF_RUN_DEAD,
  HF_RUN_WON,
} hf_run_outcome;

// The run's full length comes from the level table, not from a constant here:
// two levels of fifteen and five minutes, defined in waves.c.
float hf_run_length(void);

typedef struct {
  uint64_t seed;
  hf_rng rng;
  // A second stream, for everything that is drawn rather than decided.
  //
  // The two used to be the same generator, and the seam cost more than it
  // looked: adding a debris chunk, or a lobe to a fireball, asked the shared
  // stream for numbers and moved every damage roll after it, so a visual change
  // was a balance change and there was no way to tell "I broke the simulation"
  // from "I changed the spark count". Measured while writing this: turning on
  // debris for the player's own hull moved the whole-run snapshot fingerprint.
  //
  // Seeded from the same seed with a different constant, so the effects of a
  // run are as reproducible as the run. Anything that touches damage, hits,
  // loot, spawn positions or an AI decision keeps using `rng`.
  hf_rng fx_rng;
  uint64_t tick;
  float time;

  hf_ship_design player_design;
  hf_ship_design designs[HF_BATTLE_DESIGNS];
  // Hulls drawn by hand, loaded from assets/ships/. Empty when the directory is
  // absent, and then everything below falls back to the generated roster, which
  // is why the generated generator is still in the tree and still works.
  hf_hull_art_set art;
  int art_start; // first design index that came from a drawing, or -1 for none
  int n_designs;

  hf_ship player;
  hf_weapon weapons[HF_WEAPON_SLOTS];
  int n_weapons;
  // How many guns this hull can carry, which is not a constant any more: a hull
  // that was drawn with three mounts has three, and a card that offers a weapon
  // to a full fit is offering a *replacement*. The old six was the number of
  // places a generator could bolt a gun to a hull it invented; a drawing says
  // how many it has, and the sheet that Filia came off is explicit that adding
  // one is not allowed.
  int mount_cap;

  hf_enemy_pool enemies;
  hf_proj_pool shots;
  hf_loot_pool loot;
  hf_chest_pool chests;
  hf_shock shocks[HF_SHOCK_MAX];
  int shock_cursor;
  hf_shotfx shotfx[HF_SHOTFX_MAX];
  int shotfx_cursor;
  hf_drone drones[HF_DRONE_MAX];
  int n_drones;
  // Strike craft, both sides, in one pool with an owner flag. Launched from a
  // hull's living hangar modules, which is why this is not an array of escorts:
  // see strike.h.
  hf_strike_pool strikes;
  hf_debris_pool debris;
  hf_fx_pool fx;
  hf_spatial hash;
  int *query_buf;
  int query_cap;

  float cam_x, cam_y, zoom;
  float shake, flash;

  // Input for this tick: thrust axis, and the point in the world the nose is
  // being asked to point at. The aim point is an input rather than something
  // derived, because a person aims with the mouse and a bot aims at where its
  // target is going to be — and the ship cannot tell the difference.
  float in_x, in_y;
  // Keyboard steering, -1..1. Held, it turns the hull at the ship's own turn
  // rate and the pointer stops steering; released, the old behaviour is back.
  // A fit built around barbettes never steers with the pointer at all — that is
  // what a broadside is.
  float in_turn;
  float aim_x, aim_y;
  // Whether levels hand out cards at all. On by default — the run's whole
  // economy is built on it — and switched off from the launcher while the tempo
  // and the guns are being settled, because a screen that stops the world to ask
  // a question nobody has an answer for yet is a screen in the way. Nothing else
  // changes: levels are still gained and still counted, the card is declined.
  bool progression;
  bool aim_valid;
  // The velocity of whatever the aim point is on, for a pilot that cannot lead a
  // round by hand: zero when a person is aiming, the target's own motion when a
  // bot is. See the note in bot_input.
  float aim_vx, aim_vy;
  bool firing_hold; // player asked to hold fire (unused for now, but wired)
  const char *bot;

  int spawn_cd;

  // Which level the run is in, and the wave plan in force within it.
  int level_index;
  float level_time;
  const hf_level_def *level_def;
  bool organic_level; // the level's enemies are living ships
  float level_banner; // 1 when a level begins, decaying: drives the title card

  // Growth. Each boss killed makes the player's hull one class larger.
  int growth_step;
  float growth_flash;

  const char *phase_name;
  float phase_power;
  int boss_phase_seen; // highest boss index already spawned
  int boss_enemy;      // enemy slot holding the living boss, or -1

  // The hull the guns are concentrating on.
  //
  // Without this every weapon re-picked the nearest enemy on every shot, the
  // nearest enemy changed several times a second, and the damage spread itself
  // thinly across the whole swarm: measured at 7644 rounds fired for 32 kills,
  // with modules clearly being destroyed the whole time. Concentrating fire is
  // what turns damage into kills.
  int focus_enemy;
  float focus_time;
  // Lets a caller take manual control of the field: a test that wants an empty
  // arena, or a scripted encounter later on.
  bool spawn_enabled;

  // Statistics the HUD reports and the tests assert on.
  uint64_t kills;
  // Salvage swept up off the wrecks during the run. It is *scrap* — what the
  // carrier will spend between runs — and no longer experience: a ship's crew
  // learns from fighting, not from collecting, and a run that could not kill
  // anything but could fly through a debris field used to level up anyway.
  uint64_t salvage;
  uint64_t mods_destroyed;
  // Modules left one hit from failing. Counted because it is the only number
  // that says whether the visible-damage model is actually being seen.
  uint64_t mods_critical;
  // Rounds heavy plate turned away, and rounds that stopped dead in it.
  uint64_t ricochets;
  uint64_t non_penned;
  uint64_t chunks_detached;
  // Single modules thrown off a hull that is still flying, as opposed to the
  // sections counted above. It is the number that says whether "modules come
  // off" is happening in play or only in the code, and it is the only way to
  // tell a busy fight from a fight where nothing is being knocked loose.
  uint64_t plates_knocked;
  uint64_t shots_fired;
  uint64_t enemy_shots;
  uint64_t elites_spawned;
  uint64_t bosses_killed;
  float run_time;
  // Frozen at the moment the player's last core module dies. A kill count
  // without it cannot tell a good run from a short one.
  float survived_time;

  // ── progression ──
  uint8_t passives[HF_PAS_COUNT];
  hf_stats stats;
  hf_stats stats_prev; // kept so a change can be applied as a ratio
  int level;
  float xp, xp_next;
  int pending_levels;  // levels earned but not yet spent on a card
  bool choosing;       // the run is paused on the card screen
  hf_card cards[HF_CARD_CHOICES];
  // When false the run picks its own cards from the seeded stream, which is
  // what keeps a headless run reproducible. A live window sets it true.
  bool interactive;
  uint64_t levels_gained;
  uint64_t chests_opened;

  // ── the chest screen ──
  //
  // A chest is the genre's slot machine, so it gets the whole frame and it
  // takes its time. The reveal is deliberately slower than it needs to be:
  // the suspense is the reward, and a chest that resolved instantly would be
  // a shopping list.
  bool opening;
  float open_t;
  hf_chest_loot open_loot;
  int open_shown;     // how many items have locked in
  bool open_done;     // all revealed; waiting on a keypress
  float open_flash;   // 1 on each lock, decaying
  int open_slot;      // which slot the player is choosing, when choosing
  bool open_choosing; // the weapon needs a home and there is a choice to make
  uint8_t pending_weapon;
  // The elemental mod waiting for a gun, or HF_WMOD_COUNT when what the picker
  // is asking about is a weapon. One picker, two questions: which mount does
  // this gun go on, and which gun does this mod go on.
  uint8_t pending_mod;
  // What the picker has done this run. A headless run answers its own picker,
  // so these are the only evidence that the path runs at all in a bench run —
  // and a fit with a hole in it (a mount below `n_weapons` with nothing in it)
  // is a bug that nothing else would notice.
  uint32_t mounts_offered;
  uint32_t mounts_replaced;
  float pickup_radius;
  // Set when the run stops. Without this the escort drones kept fighting after
  // the player died, the spawner kept spawning, and a "20 minute run" that
  // ended at 59 seconds still reported 392 kills.
  uint8_t outcome;
  float outcome_at;   // run time at which it ended
  bool outcome_banked; // the scrap has been awarded and written down
  // Whether banking a run also writes the record to disk. A live run does; a
  // headless one has to be able to produce a truthful summary screen without
  // touching a real player's progress file.
  bool persist_meta;
  float outcome_fade;  // 0..1, the summary screen easing in

  // What the carrier contributed to this run, so the summary can say so.
  hf_meta_bonus bonus;
  int ship_index;
} hf_battle;

// `meta` may be NULL, which means a clean run with no permanent upgrades and
// the default hull. Every balance measurement uses NULL, so a measurement is
// about the game rather than about how long the machine has been playing.
bool hf_battle_init(hf_battle *b, SDL_Renderer *ren, uint64_t seed, const char *bot, const hf_meta *meta);

// Binds the current fit to the hull's own mounts, and clamps it to the number of
// mounts there are. Called by hf_battle_init and by everything that replaces the
// player's hull or its guns; a test that stages a different hull under a run has
// to call it too, or the guns keep pointing at mounts that no longer exist.
void hf_battle_rebind_mounts(hf_battle *b);

// Banks the finished run's scrap and writes the record. Safe to call more than
// once: the second call does nothing, which matters because the summary screen
// is drawn for many frames.
uint64_t hf_battle_bank_run(hf_battle *b, hf_meta *meta);

// Ends a run because the player walked away from it rather than because the
// ship was destroyed. A run still in progress has no outcome, so it cannot be
// banked -- and until this existed, a run lost to a closed window (a desktop
// binding, a click on the X) paid nothing, while being shot down paid for the
// kills so far. Leaving is an ending too, and the ordinary bank path pays for
// it. Does nothing to a run that has already ended.
void hf_battle_abandon_run(hf_battle *b);

void hf_battle_free(hf_battle *b, SDL_Renderer *ren);

// Fills the projectile pool with one round of every (style, kind) pair the
// weapon table can produce, laid out so one frame shows all of them. Called by
// the C shot path and, through the bridge, by the Godot build — the comparison
// only means something if both are drawing the same rounds in the same places.
int hf_battle_stage_weapon_styles(hf_battle *b);

// One explosion, placed and aged to a chosen moment, for a screenshot. See the
// definition for why a peak that lasts a fifth of a second cannot be caught by
// playing until it happens.
int hf_battle_stage_blast(hf_battle *b, float radius, int strength, float age);
void hf_battle_tick(hf_battle *b, SDL_Renderer *ren, float dt);

// Spawns one enemy of a chosen design on a ring around the player.
hf_enemy *hf_battle_spawn_enemy(hf_battle *b, SDL_Renderer *ren, int design_idx, float radius);

// Picks the nearest living enemy to a point, or -1. Uses the spatial index.
int hf_battle_nearest_enemy(const hf_battle *b, float x, float y, float max_range);

// Raises a blast front. Exposed so the tests can drive one on demand, and so
// anything added later — a boss's death throes, a mine — goes through the same
// path as a dying cruiser.
void hf_battle_raise_shockwave(hf_battle *b, float x, float y, float radius, float damage, bool flesh);

// Test seam: one enemy built exactly the way the spawner builds it, with no
// world around it. The role table and the loadout it produces are then read
// directly rather than inferred from what the player happens to see, and a test
// that checks "a brawler carries the short guns" cannot pass by agreeing with a
// second copy of the numbers.
void hf_battle_configure_enemy_for_test(hf_enemy *e, hf_faction faction, hf_size_class size, hf_rng *rng);

// Rebuilds the player's hull one class larger, keeping the weapons and the
// build. Called when a boss dies; also the whole point of killing one.
void hf_battle_grow_player(hf_battle *b, SDL_Renderer *ren);

// Pops a chest: rolls its contents and puts the reveal on screen.
void hf_battle_open_chest(hf_battle *b, int chest_index);

// Confirms the chest screen. While a new weapon is waiting for a slot this
// chooses where it goes.
void hf_battle_confirm_chest(hf_battle *b, int choice);

// Installs the weapon that is waiting into the mount the player picked. The one
// answer to the picker, whether a chest item or a level-up card put it up.
void hf_battle_place_weapon(hf_battle *b, int slot);

// Refuses what is on screen: the waiting weapon, the offered card, or a chest
// reveal that has finished. The other answer to the same three screens, and the
// only one that costs nothing — which a full fit needs, because every other
// answer replaces a gun.
void hf_battle_decline(hf_battle *b);

// True while the run is stopped for a chest, a card screen, a mount picker or an
// ending.
static inline bool hf_battle_paused(const hf_battle *b) {
  return b->choosing || b->opening || b->open_choosing || b->outcome != HF_RUN_ACTIVE;
}

// Takes one of the three offered cards. This is the only decision the player
// makes besides where to fly, so it is also the only input the run accepts.
void hf_battle_choose(hf_battle *b, int card_index);

#endif // HF_BATTLE_H
