// weapons.h — the auto-firing guns.
//
// Vampire Survivors' central bargain is that the player never aims. Movement
// is the only decision, and the guns decide for themselves what to shoot. That
// makes the weapon table the game's real content, so it is data rather than
// code: a row here is a whole weapon, and the upgrade milestones only ever
// scale the numbers in it.
//
// Muzzles come from the hull. A ship's weapon modules (see ship.h) are where
// its guns actually are, so shots leave the barrels the artwork draws and a
// hull that has lost its hardpoints visibly stops shooting from them.
#ifndef HF_WEAPONS_H
#define HF_WEAPONS_H

#include "engine/core.h"
#include "engine/snd.h"
#include "game/build.h"
#include "game/damage.h"
#include "game/projectile.h"

typedef enum {
  HF_WPN_AUTOCANNON = 0, // rapid, weak, forgiving
  HF_WPN_RAILGUN,        // slow, heavy, punches through a line of hulls
  HF_WPN_MORTAR,         // lobbed, bursts, and tears sections off
  HF_WPN_MISSILES,       // a homing salvo
  HF_WPN_PD_LASER,       // short range, very fast, shreds whatever is close
  HF_WPN_BEAM,           // a continuous cutter: hits instantly, along a line
  HF_WPN_FLAK,           // a wide cone of shrapnel
  HF_WPN_PLASMA,         // slow and enormous
  HF_WPN_ION,            // disables what it hits
  HF_WPN_ARC,            // lightning that jumps between hulls
  HF_WPN_MINES,          // leaves charges behind the ship
  HF_WPN_DRONES,         // escorts that fight on their own

  // ── the kinetic family ──
  //
  // Everything here throws a solid round and nothing else: no blast, no beam,
  // no homing. What separates them is rate, calibre and how long the gun takes
  // to come up to speed, which is the axis the player actually feels — a
  // gatling that is already spinning when the target appears is a different
  // weapon from a main gun that fires once and makes it count.
  //
  // They are base weapons, not evolutions, so they came from the ordinary drop
  // pool and their `rarity` was what decided how often (see hf_rarity_weight in
  // weapons.c — the weights were already there, these rows are what filled them
  // out). Nothing drops weapons at the moment; the column is kept with them.
  HF_WPN_GATLING,        // spins up, then a stream: weak per round, relentless
  HF_WPN_TWIN_HEAVY,     // two heavy barrels in one volley
  HF_WPN_ROTARY,         // slow to spin, then a hail of artillery
  HF_WPN_MAIN_GUN,       // one shot, through the ship and out the other side

  // ── the two guns the player's own hull is drawn with ──
  //
  // Filia's sheet is explicit about what she carries and what she does not: one
  // turret with a pair of autocannon barrels, two machine guns in armoured nests
  // in the stern, and no missiles, no lasers and no fourth mount. So the
  // autocannon above is *her* gun and these two are the other half of it: the
  // machine gun that goes in the nests, and the blaster, which is what everything
  // else in the sky shoots with.
  //
  // They are rows like any other — the fire code never special-cases an id — and
  // what separates them is behaviour rather than damage. The autocannon fires
  // slowly, alternates its two barrels and throws a shell that bursts; the
  // machine gun is quick, small and swings onto a target almost at once; the
  // blaster is a bolt of light that a plate does not ricochet, because there is
  // nothing solid in it to bounce.
  HF_WPN_MG,
  HF_WPN_BLASTER,
  HF_WPN_BASE_COUNT,

  // ── evolved forms ──
  //
  // What a maxed weapon becomes when its partner passive is also maxed and
  // something hands it over. They are not "the same gun but more": each is meant
  // to
  // change what the weapon is for, which is why they get their own rows rather
  // than a multiplier.
  HF_WPN_EV_GATLING = HF_WPN_BASE_COUNT,
  HF_WPN_EV_LANCE,
  HF_WPN_EV_SIEGE,
  HF_WPN_EV_SWARM_POD,
  HF_WPN_EV_INTERCEPTOR,
  HF_WPN_EV_CUTTER,
  HF_WPN_EV_STORM,
  HF_WPN_EV_SUNFIRE,
  HF_WPN_EV_DISRUPTOR,
  HF_WPN_EV_CROWN,
  HF_WPN_EV_MINEFIELD,
  HF_WPN_EV_HIVE,
  // ...and the ends of the kinetic family's four lines.
  HF_WPN_EV_CYCLONE,   // the gatling, turned into a wall of rounds
  HF_WPN_EV_BROADSIDE, // the twin mounts, turned into a rolling salvo
  HF_WPN_EV_HAILSTORM, // the rotary, at speed, with artillery falling out of it
  HF_WPN_EV_NOVA,      // the main gun, charged
  HF_WPN_COUNT
} hf_weapon_id;

static inline bool hf_weapon_is_evolved(uint8_t id) { return id >= HF_WPN_BASE_COUNT && id < HF_WPN_COUNT; }

// Weapons that do not simply spawn a round and let it fly. Each of these needs
// the battle layer to resolve it, because only that layer knows where the
// enemies are.
typedef enum {
  HF_FIRE_NORMAL = 0, // spawned ordinary rounds; nothing more to do
  HF_FIRE_HITSCAN,    // damage everything along a line, right now
  HF_FIRE_CHAIN,      // damage the target, then jump to its neighbours
  HF_FIRE_DRONE,      // ensure the drone escort exists
} hf_fire_mode;

// How a gun is bolted to the hull, which decides who aims it.
//
// Until this existed every weapon tracked the nearest enemy by itself, and the
// player's only input was thrust. That is fine for a game about positioning
// and wrong for one where the HUD promises "mouse aim": the ship auto-rotated
// away from wherever the player was looking, and nothing they did changed
// where a shot went.
//
// Now the mount decides:
//   FIXED  — bolted down the hull's axis. The player aims it by flying, and
//            nothing fires unless the nose is already on the target.
//   TURRET — tracks within an arc. Forgiving, and it costs a slot that a fixed
//            mount would have used for more damage.
//   OMNI   — point defence: fires on its own at whatever comes closest,
//            regardless of where the ship is pointing.
typedef enum {
  HF_MOUNT_FIXED = 0,
  HF_MOUNT_TURRET,
  HF_MOUNT_OMNI,
  // A barbette on the beam, which is what a broadside cruiser is built around:
  // the ship does not have to point at what it is shooting, and the arc is
  // measured from the beam instead of from the nose.
  HF_MOUNT_BROADSIDE,
  HF_MOUNT_COUNT,
} hf_mount;

// How a volley is laid out in the air.
//
// Every weapon used to spread the same way — a random offset inside a cone —
// so a shotgun, a flak burst, a rotary cannon and a mortar were the same gun
// with different numbers, and the numbers were the only thing a player could
// learn to read. The pattern is now part of what a weapon is: it decides where
// each round of a volley goes, and two weapons that differ only in cadence and
// damage no longer look alike in flight.
typedef enum {
  // A fan: the rounds are dealt evenly across the cone and every one of them
  // is still aimed at the target. This is what makes a shotgun a shotgun
  // rather than a random cloud — the edge pellets are the pattern, not a
  // mistake.
  HF_SPREAD_CONE = 0,
  // Every direction at once, evenly spaced. A burst that clears the space
  // around the muzzle instead of hosing one bearing.
  HF_SPREAD_RING,
  // Two rings at two radii in counter-phase, so the rounds land on twice as
  // many bearings as there are rounds. The next step up from RING: the same
  // idea with the gaps taken out.
  HF_SPREAD_STAR,
  // A stream that walks: each volley is offset a little further round its own
  // cone, by the golden angle, so sustained fire wanders without ever settling
  // into the same few bearings. Rotary guns.
  HF_SPREAD_SPIRAL,
  // A stream that walks on purpose: the offset swings slowly from one edge of
  // the cone to the other and back. A repeater being walked across a target.
  HF_SPREAD_SWEEP,
  // A queue: the rounds leave one after another down the firing line and hold
  // that order in flight. Laid charges — mines, and anything else that wants
  // to leave a line of them behind.
  HF_SPREAD_RIPPLE,
  // One blow strung out down the line rather than several rounds: the queue is
  // the shot. Its length grows with level and every round carries a share of
  // the same total, so the lance gets longer, not heavier.
  HF_SPREAD_LANCE,
  // No pattern at all. Independent random offsets and a random speed spread,
  // for a weapon that is crude and should not pretend otherwise.
  HF_SPREAD_SCATTER,
  HF_SPREAD_PATTERN_COUNT
} hf_spread_pattern;

typedef struct {
  const char *name;
  const char *short_name;
  float cooldown;    // seconds between volleys
  float damage;
  float speed;
  float life;        // seconds before the round expires
  float spread_rad;  // cone half-angle; the pattern decides who gets which part of it
  int pellets;       // rounds per volley
  uint8_t pattern;   // hf_spread_pattern
  // Radians per second the round's heading turns in flight, drawn per round
  // from the volley's stream. A round that drifts is a round whose accuracy
  // depends on range: it is a threat at three hundred units and a hope at
  // eight hundred. Zero flies straight.
  float dispersion;
  float blast;       // area-of-effect radius, 0 for a single hit
  // Hulls a round passes through *in addition* to the one it hit, so a plain
  // round is 0 and one that skewers a line is 1 or 2. The exception is the
  // evolved superweapons, which set `pierces_hulls` and stop at nothing — see
  // hf_weapon_pierce(). Nothing ordinary passes through a hull: a laser that
  // ignores the ship in front of it makes every shot behind that ship a lie,
  // and it was the railgun's four and the lance battery's twelve that did it.
  int pierce;
  float homing;      // turn rate in radians per second
  float radius;      // collision radius
  hf_proj_kind kind;
  uint8_t style;     // hf_proj_style, what the round looks like in flight
  float range;       // the weapon will not bother firing past this
  int rgb[3];
  uint8_t mode;        // hf_fire_mode
  float mode_param;    // chain jumps, beam width, and so on
  bool pierces_hulls;  // a superweapon: passes through everything on its line
  uint8_t mount;       // hf_mount
  float arc;           // radians a turret can swing off the hull's axis
  uint8_t rarity;      // hf_rarity, for base weapons

  // The evolution recipe. A base weapon at maximum level, with this passive
  // also at maximum, turns into `evolves_into` the next time something pays it
  // out. Nothing does at the moment — the chest was what did, and it is gone —
  // so these two columns are the recipe and its reader, waiting. Evolved weapons
  // leave both fields at zero: they are the end.
  uint8_t evolve_passive; // hf_passive_id, or HF_EVOLVE_NONE
  uint8_t evolves_into;   // hf_weapon_id, or HF_EVOLVE_NONE

  // Seconds of sustained fire to reach full rate, 0 for a gun that fires at its
  // rate from the first round. A rotary cannon is not a fast gun that happens to
  // be slow at first: the barrels have to be turning, and the rate climbing
  // while they do is the whole feeling of the weapon. The spin is a state of the
  // *gun* (see hf_weapon.spin), and the rate it produces is applied in
  // hf_weapon_cooldown — one place, so the player's guns and the enemies' guns
  // cannot disagree about what a spinning barrel does.
  float spin_up;

  // ── the mount, as opposed to the gun ──
  //
  // How fast the barrels swing onto what the gun is aimed at, in radians per
  // second, and how many barrels there are. Both are as much a property of the
  // mount as of the weapon, which is why a hull may override them (see
  // hf_hardpoint): the same autocannon in a battleship's turret and in a
  // destroyer's barbette are two different things to aim, and a turret that
  // snaps onto a crossing fighter as if it weighed nothing is not a turret.
  //
  // `barrels` is 2 for a twin mount, and a twin mount *alternates*: the rounds
  // leave one barrel and then the other, which is what makes a pair of barrels
  // read as a pair rather than as one barrel firing twice as often. Zero means
  // one barrel and the default swing for the mount type.
  float traverse;
  uint8_t barrels;
  float barrel_sep; // world units between the two barrels' centrelines
} hf_weapon_def;

#define HF_EVOLVE_NONE 0xFF

// The allowance a superweapon's round is given instead of a count: it is meant
// to pass through whatever is on its line, and a finite number is what keeps
// "whatever" from being an unbounded loop if a level ever lines up a fleet end
// to end. Sixty-four hulls on one line is more than any wave has ever spawned.
#define HF_PIERCE_ALL 64

// How much hull a round from this weapon passes through. One function rather
// than the same ternary in the two places that build a projectile, because a
// rule with two copies is a rule that drifts apart — which is how the drawn
// hull row table and the generator's came to disagree.
int hf_weapon_pierce(const hf_weapon_def *def);

// How far a round from this weapon gets before it expires: speed times life.
//
// This is the number that decides whether a gun can be used from where a role
// wants to sit, so it is what the enemy loadout is sorted by — a brawler takes
// the short guns because it means to be close, a kiter the long ones because it
// does not.
float hf_weapon_reach(const hf_weapon_def *def);

// The weapon this one becomes, or HF_WPN_COUNT when it does not evolve.
uint8_t hf_weapon_evolution_of(uint8_t id);
// Whether this weapon and the given passive levels together make an evolution
// ready to fire.
bool hf_weapon_evolution_ready(uint8_t id, int weapon_level, const uint8_t *passive_levels);
// The passive a weapon wants before it will evolve, or HF_EVOLVE_NONE.
uint8_t hf_weapon_evolution_passive(uint8_t id);

// A weapon's display tier: evolved weapons are their own tier above legendary.
hf_rarity hf_weapon_rarity(uint8_t id);

extern const hf_weapon_def HF_WEAPONS[HF_WPN_COUNT];

#define HF_WEAPON_SLOTS 6
#define HF_WEAPON_MAX_LEVEL 8

// Elemental mods, fitted to one gun at a time.
//
// The player asked for upgrades that go on a *specific* weapon of their
// choosing, and the game already has the idiom for that: an offer names a mod
// and the player points at the gun that gets it. So a mod is not a global buff
// and not a new weapon — it is a level on a gun, and two weapons of the same
// kind would not fire alike.
//
// The first two change the round as it leaves the barrel (a wider burst, a
// deeper bite); the last three change what happens where it lands, which is why
// the round has to carry which mods it was fired with — the collision layer sees
// a projectile, not the gun that threw it.
typedef enum {
  HF_WMOD_MINI_BLAST = 0, // the round bursts on impact
  HF_WMOD_PENETRATOR,     // and keeps going
  HF_WMOD_INCENDIARY,     // sets the module it hit alight
  HF_WMOD_SHRAPNEL,       // throws fragments into the hull beside it
  HF_WMOD_ELECTRIC,       // arcs into the next module along
  HF_WMOD_COUNT
} hf_wpn_mod;

#define HF_WMOD_MAX_LEVEL 3
// The three landing mods travel in one byte on the round, two bits each, so a
// level is worth something and not merely present.
#define HF_WMOD_SHIFT(mod) (2u * ((unsigned)(mod) - (unsigned)HF_WMOD_INCENDIARY))
#define HF_WMOD_PACK(w, mod) ((uint8_t)((w)->mods[(mod)] << HF_WMOD_SHIFT(mod)))
#define HF_WMOD_LEVEL(mask, mod) ((uint8_t)(((mask) >> HF_WMOD_SHIFT(mod)) & 0x3u))

// What a mod is called and what it does, for the screen that asks which gun gets
// it. In a table rather than at the call
// sites, because otherwise the names of these five are written once in C, once
// in the bridge and once in GDScript, and the three drift.
typedef struct {
  const char *name;
  const char *desc;
  int rgb[3];
} hf_wmod_def;

extern const hf_wmod_def HF_WMODS[HF_WMOD_COUNT];

typedef struct {
  uint8_t id;
  uint8_t level;
  float cd;      // seconds until it can fire again
  float aim;     // radians, where the barrels currently point
  float flash;
  // 0..1, set to 1 on the frame it fires and decaying: how far the barrels have
  // run out of their mount. Both the *drawing* and the point the round leaves
  // from are moved by it, because a naval gun's round leaves the barrel it ran
  // out of — that is what "the gun recoils" means, and it is not decoration.
  float recoil;
  // How many volleys this gun has fired, which is the whole of the state the
  // walking patterns need. It is a counter rather than a clock because a
  // pattern has to be derivable from the simulation and nothing else: the same
  // seed then gives the same stream of fire, frame for frame.
  uint32_t volleys;
  // Which hardpoint the last volley left from, so the flash is drawn on the
  // barrel that actually fired rather than on all of them at once.
  uint8_t muzzle;
  // How far the barrels have spun up, 0..1, for a weapon whose table row sets
  // spin_up. Rises while the gun is firing and falls while it is not, so a
  // rotary that has been quiet has to be brought back up to speed.
  float spin;
  // Elemental mods, one level each, 0 for a gun that has none.
  uint8_t mods[HF_WMOD_COUNT];
  // Which of the hull's mounts this gun is bolted to, or -1 for a hull that
  // declares none: the muzzle, the field of fire and the masking rule all come
  // from there.
  int8_t hardpoint;
  // Which of the mount's barrels fires next. A twin mount alternates, so the two
  // barrels are two places on the hull and two flashes, not one place twice.
  uint8_t barrel;
  // How far the barrels still are from where they have been told to point, in
  // radians. A gun that is not on target does not fire: the round follows the
  // barrel, and a barrel that is still coming round is not pointing at anything.
  float aim_err;
  // How far off the firing solution the barrels may be and still shoot, for the
  // target in front of them right now. A hull is a large object: a shell that
  // lands beside it still hurts, so the tolerance is the angle the target
  // subtends plus what the burst covers — and a gun whose turret is chasing
  // something crossing at knife range is therefore still firing while it
  // follows, instead of waiting for a precision it can never reach.
  float aim_tol;
  // Set while this gun is held silent by one of the ship's own mounts laid
  // across its nest. It is a *reason* rather than a cooldown, and the player is
  // owed it: a gun that stops firing with nothing on the screen to say why reads
  // as a bug.
  uint8_t masked;
  // How long this gun has been held silent by that rule, in ticks, and how long
  // it has spent waiting for its barrels to come round. Both are diagnostics a
  // player is owed when a gun is quiet: "masked" and "still swinging" are two
  // different answers to "why is that thing not shooting".
  uint32_t masked_ticks;
  uint32_t swing_ticks;
  uint32_t field_ticks;   // the target was outside this mount's field of fire
  uint32_t hold_ticks;    // nothing to shoot at, or nothing in range
} hf_weapon;

// How close counts as "the barrels are on it", in radians. Three degrees: a
// turret that is a hair off still puts a shell into a hull the size of a
// building, and demanding more would make a slow mount fire nothing at all.
#define HF_AIM_ON_TARGET 0.052f

// How far a barrel runs out when it fires, in world units. It is what makes a
// naval gun look like one: the round leaves, the barrel comes back, and the next
// round comes from the other barrel — the "travel" of a twin mount.

// How fast this gun's barrels come round: the row's own figure, or the default
// for its mount type.
float hf_weapon_traverse(const hf_weapon_def *def);

// Swings the barrels toward `want` at `traverse` radians a second, and records
// how far off they still are. Nothing about a mount is instant any more.
void hf_weapon_track(hf_weapon *w, float want, float traverse, float dt);

// Whether the barrels have arrived.
bool hf_weapon_on_target(const hf_weapon *w);

// Where a gun has to be pointed for its round to arrive with a target at
// (tx, ty) moving at (tvx, tvy): the gun's own lead, measured from its mount.
float hf_weapon_bearing(const hf_weapon *w, const hf_ship *owner, float tx, float ty, float tvx, float tvy);

// Fits one level of a mod, saturating at HF_WMOD_MAX_LEVEL. Returns true when
// something changed, so the caller can tell whether it did anything.
bool hf_weapon_add_mod(hf_weapon *w, uint8_t mod);

// Every mod level on the gun, two bits each, in enum order. The mount picker
// reads this to say which of the guns already carry the mod being fitted —
// which is the whole question when the player is choosing between two of them.
uint16_t hf_weapon_all_mods(const hf_weapon *w);

// How far off its own beam a centre-line mount has to be laid before it masks
// the beam nest on that side, in radians. Thirty-four degrees either side of the
// beam: a turret swung out over a flank is across the nest's line, and one that
// is merely a little off the centreline is not.
#define HF_NEST_MASK 0.60f

// Whether a bearing `off` radians off the nose is inside a field of fire centred
// on `bearing` with half-width `arc` — what a hull that declares its own mounts
// uses, in place of the mount *type*.
bool hf_field_in_arc(float off, float bearing, float arc);

// The bearing inside that field closest to `off`, so barrels can be seen to
// swing to the edge of what they cover and stop.
float hf_field_clamp(float off, float bearing, float arc);

// Whether a gun in a beam nest is masked by a centre-line mount laid across it.
bool hf_nest_masked(int nest_side, float centre_bearing);

// Whether a target `off` radians off the hull's nose is inside the arc of a
// mount. A forward mount takes |off| <= arc; a broadside mount takes what is
// within `arc` of either beam, and nothing fore or aft — a turret on the beam
// firing down the ship's own length is firing into its own hull.
bool hf_mount_in_arc(uint8_t mount, float off, float arc);

// Whether a fit fights from its broadsides. Such a ship does not steer with the
// pointer: it holds its course and the pointer is where the guns are laid.
bool hf_fit_is_broadside(const hf_weapon *weapons, int n);
// The bits a round from this gun should carry, for the collision layer.
uint8_t hf_weapon_mod_mask(const hf_weapon *w);

// Level scaling, applied on top of the table row. Kept in one place so that the
// damage the game deals and the level the screens report cannot disagree about
// what a level actually buys.
float hf_weapon_damage(const hf_weapon *w);
float hf_weapon_cooldown(const hf_weapon *w);
// Advances a gun's spin. `firing` is what the caller knows and this function
// does not: the player's guns are firing while they are between shots.
void hf_weapon_spin_tick(hf_weapon *w, float dt, bool firing);
int hf_weapon_pellets(const hf_weapon *w);

// How much slop the mount itself contributes, in radians, on top of whatever
// the pattern asks for.
//
// Accuracy belongs to the mount as much as to the gun: a barrel bolted down
// the hull's axis puts the round where the hull is pointing, a turret is
// always a little behind the target it is swinging onto, and point defence is
// spraying at whatever came closest. Added to the pattern's own spread rather
// than multiplied into it, because multiplying would quietly erase a
// shotgun's cone — a fixed mount is more accurate than the same gun on a
// turret, not narrower than it.
float hf_weapon_mount_jitter(uint8_t mount);

// The voice a weapon fires with. Evolved weapons deliberately reuse their
// base weapon's voice rather than getting a table row each: twelve more
// synthesiser definitions would be twelve more chances for one of them to be
// silent, and the escalation is already audible in the cadence and the weight.
hf_snd_id hf_weapon_sound(uint8_t id);

void hf_weapon_init(hf_weapon *w, hf_weapon_id id);

// Fires one volley if the weapon is off cooldown and the target is in range,
// spawning rounds from the ship's own hardpoints. Returns true if it fired.
//
// The target's velocity is required, not optional: a round takes long enough
// to arrive that a fighter crossing at speed is two hundred units away by the
// time it gets there, and the first version of this aimed at where the target
// was. It fired at its maximum rate and hit almost nothing — 255 rounds per
// kill, measured — which looked like weak guns and was actually broken aim.
// `did_fire` reports whether a volley actually left the ship. It cannot be
// inferred from the return value, because a gun that is merely cooling down and
// a gun that fired ordinary rounds both have nothing special to resolve — and
// counting the former as a shot made the tally read twenty thousand rounds in
// twenty-five seconds.
hf_fire_mode hf_weapon_try_fire(hf_weapon *w, hf_proj_pool *pool, const hf_ship *owner, float tx, float ty, float tvx,
                                float tvy, bool has_target, hf_rng *rng, bool *did_fire);

// The muzzle the next volley would leave from, in world space. Used by the
// battle layer to start a beam or a chain at the gun that fired it.
void hf_weapon_muzzle(const hf_weapon *w, const hf_ship *owner, float *ox, float *oy);

// How far the barrels run out on firing, as a fraction of how far they stick out
// of their mount. A fraction and not a number of units: the reach is measured off
// each mount's own drawing (see mount_reach), so a stubby nest's barrels travel a
// little and a long main gun's travel a lot, which is what the eye expects from
// the size of the thing.
#define HF_RECOIL_FRACTION 0.10f

// Every barrel of one gun, in the hull's own frame and relative to its centre:
// one entry per barrel, `sep` apart for a twin and `reach` out along the aim.
// The renderers draw a muzzle flash at each of these, which is the only way a
// flash can be where the barrel is rather than where the plate is.
int hf_weapon_muzzles(const hf_ship *owner, const hf_weapon *w, float *xs, float *ys, int cap);

#endif // HF_WEAPONS_H
