// damage.h — a ship instance, and the destruction model that eats it.
//
// A design (ship.h) is immutable, shared and baked once. An instance is the
// mutable half: which of its modules still exist, and the private copy of the
// artwork that has the dead ones cut out of it.
//
// The destruction model works in three steps, and the middle one is the whole
// point of the game:
//
//   1. A hit lands on a module, which loses hit points and eventually dies.
//      Dead modules are erased from the instance's artwork, so the hull
//      visibly develops holes.
//   2. The core module floods the module graph. Anything the flood cannot
//      reach has just been cut off from the ship — a wing held on by nothing,
//      a whole bow section whose spar was shot through.
//   3. Each unreachable connected group is reported as a chunk: it is still
//      intact, still painted, and about to become a flying piece of wreckage.
//      Detaching it is the caller's job, because only the caller knows what
//      velocity the parent had and where the wreckage should go.
//
// Order matters and is enforced by the API: chunks are reported while their
// pixels are still in the artwork, so they can be cut out and flown off, and
// only then removed from the hull by hf_ship_remove_chunks().
#ifndef HF_DAMAGE_H
#define HF_DAMAGE_H

#include "engine/gfx.h"
#include "game/fx.h"
#include "game/ship.h"

#define HF_MAX_CHUNKS 8

// The visible damage a module can be in, worst first. Four steps rather than a
// continuous value, because the artwork is only rebuilt when the *drawn* state
// changes: a hull under fire must not pay for a sprite rebuild on every round
// that lands on it.
typedef enum {
  HF_DMG_PRISTINE = 0,
  HF_DMG_SCARRED = 1,  // scorched, one split
  HF_DMG_GOUGED = 2,   // charred through, splits widening
  HF_DMG_CRITICAL = 3, // light coming through the splits
} hf_damage_tier;

// How well a round defeats heavy plate.
//
// Heavy armour is not a bigger hit point number: it can refuse a round. What
// refuses it is the angle and the round, which is what makes flanking an
// armoured hull — or bringing a railgun instead of an autocannon — a decision
// rather than a formality.
typedef enum {
  HF_PEN_LIGHT = 0, // autocannon, flak, point defence: turned by heavy plate
  HF_PEN_KINETIC,   // railgun, ion: defeats plate unless the angle is bad
  HF_PEN_HEAVY,     // plasma, mortar, missile, blast: plate is not a defence
  // A bolt of light. Plate neither turns it nor ricochets it, because there is
  // nothing solid in it to bounce: it arrives, it burns, and what it burns keeps
  // burning. Only the blaster carries this, and it carries it so that a fight
  // between two ships armed with nothing else is a fight about heat and time
  // rather than about who happens to be side-on.
  HF_PEN_ENERGY,
} hf_pen_class;

// How a hit ended, when it did not simply bite.
typedef enum {
  HF_STOP_NONE = 0,
  HF_STOP_PLATE,    // failed to penetrate: a fifth of the damage, no splash
  HF_STOP_RICOCHET, // deflected: nothing structural at all, round flies on
} hf_stop_kind;

// What a hull did when it came apart. Named rather than boolean because the
// two look nothing alike: a break-up sheds sections, a detonation is a light.
typedef enum {
  HF_CATA_NONE = 0,
  HF_CATA_BREAKUP,   // the structure went; the hull comes apart in sections
  HF_CATA_DETONATION // the reactor or a magazine took the whole ship with it
} hf_catastrophe;

// Blasts that happened inside the hull during one hit: a magazine chain, or a
// reactor going up. Reported so the caller can put light and a shockwave where
// they actually were, rather than one generic puff at the aim point.
#define HF_MAX_DETONATIONS 6
typedef struct {
  float x, y, r;
} hf_detonation;

// A connected group of modules that has lost its path to the core, with
// everything needed to turn it into a flying piece of wreckage.
typedef struct {
  uint8_t mods[HF_MOD_MAX];
  int n_mods;
  float local_x, local_y; // centroid in the parent's local frame
  int px, py, pw, ph;     // bounding box in the parent's sprite pixels
  int hp;                 // total remaining hit points in the group
} hf_chunk;

// A module that was knocked out by this hit and is still attached to the rest
// of the hull.
//
// A section that loses its path to the core is a chunk, and a chunk is already
// a flying piece: it leaves as one body and takes its pixels with it. A module
// that dies where it stands — the common case, and the one a player causes with
// every burst that lands — used to become a hole and nothing else, which reads
// as a hull being erased rather than shot apart. What the caller needs in order
// to answer that is where the module was, how big it was in the artwork, and
// what it was made of.
//
// The list is capped because a magazine chain can kill a dozen modules in one
// hit, and a dozen bodies is a dozen textures cut out of one hull in one tick.
#define HF_MAX_FLAKES 8
typedef struct {
  uint8_t mod;            // index in the design
  uint8_t kind;           // hf_cell_kind, so the caller can choose the sparks
  float local_x, local_y; // centroid in the parent's local frame
  int16_t px, py, pw, ph; // its rect in the parent's sprite pixels
} hf_flake;

typedef struct {
  int mods_destroyed; // killed by this hit
  // Two bytes, not one: a drawn capital has 134 modules and the index of the
  // one that was hit was being truncated at 127, so on exactly the hulls where
  // a hit should throw the most smoke and the biggest blast there was nothing
  // at all — `primary_mod` came back negative and the caller skipped the effect.
  int16_t primary_mod; // the module the shot landed on, or -1

  // Where that module sits in the world, so the caller can put the burst in
  // the right place. A hit that reports only a count can only be answered with
  // a generic puff at the aim point, which is not where the hole is.
  float primary_x, primary_y;
  uint8_t primary_kind;

  bool core_lost;     // the reactor or the bridge went
  bool any_damage;    // something at all came off the shield/armour/modules
  // What the hit actually cost the target, across shield, armour and structure,
  // including everything a burst splashed onto its neighbours. It is not the
  // same number as the one the weapon was fired with, and the difference is the
  // whole reason it is here: a shell that bursts for thirty does its work over
  // half a dozen modules, and a run that pays experience for fighting has to be
  // paid for what it did rather than for what it was holding.
  float damage_done;
  int n_chunks;
  hf_chunk chunks[HF_MAX_CHUNKS];
  int n_mods_alive;

  // ── how the round met the plate ──
  //
  // `stopped` is what the caller needs to answer a ricochet: the round is
  // still flying, and `refl_x, refl_y` is the unit direction it leaves along.
  // Without it a deflection can only be drawn as a slightly different spark,
  // which is exactly the feedback that makes a player think the game is broken
  // rather than that they are shooting the wrong part of the ship.
  uint8_t stopped;      // hf_stop_kind
  float refl_x, refl_y; // world-space direction a deflected round leaves along
  bool marked;          // the plate took a scar, even though nothing died

  // ── what went off ──
  uint8_t n_detonations;
  hf_detonation detonations[HF_MAX_DETONATIONS];
  uint8_t catastrophe; // hf_catastrophe
  float cat_x, cat_y;
  // The structure just failed and the hull is on a fuse. Nothing has come off
  // yet: this is the moment to shout about it, not to spawn wreckage.
  bool fuse_lit;

  // Modules this hit left in the critical tier, so the caller can put smoke on
  // a hull that is visibly about to fail before it does.
  int mods_critical;

  // ── what was knocked off it ──
  //
  // Only modules that died while the hull is still a hull: once the structure
  // goes, the whole ship is chunks and those already leave as bodies. A hull
  // that is merely being shot apart is the case this exists for.
  int n_flakes;
  hf_flake flakes[HF_MAX_FLAKES];
} hf_hit_result;

// How a shield is doing.
//
// A pool that refills is not a mechanic; a shield that stays down for a few
// seconds after it breaks is, because it turns a bad moment into a decision
// about whether to keep fighting or break off. The state is what the bubble is
// drawn from, so the player reads it without looking at the bar.
typedef enum {
  HF_SHIELD_UP = 0,    // holding, and regenerating if it has anything to regain
  HF_SHIELD_STRESSED,  // just took a hit; the emitter is still settling
  HF_SHIELD_BROKEN,    // down entirely, and slow to come back
  HF_SHIELD_RISING,    // coming back up from a break
} hf_shield_state;

// A ripple on the shield bubble.
//
// A shield that reports only "I was hit" can be drawn as a flash, and a flash
// tells the player nothing they did not already know. A ripple carries *where*,
// which is the one piece of information a hit actually delivers: which side the
// fire is coming from. Kept in the hull's own frame so it turns with the ship,
// and short-lived, because the bubble is a surface and a ripple is a
// disturbance travelling across it.
#define HF_SHIELD_RIPPLES 4
typedef struct {
  float lx, ly; // where on the bubble, in the hull's local frame
  float age;    // 0 at the moment of the hit, 1 when it has faded out
  float power;  // how hard, so a heavy round reads differently from a light one
} hf_shield_ripple;

typedef struct {
  const hf_ship_design *design;
  float x, y, rot;
  float vx, vy, ang_vel;

  float shield, shield_max;
  // Armour, per module. It used to be one pool for the whole ship, which meant
  // a hit on the stern cost the same armour as a hit on the bow and "armour"
  // was really a second health bar with a different name: it halved every hit
  // until it was gone, wherever the hit landed.
  //
  // Now each module carries its own plating, in proportion to what it is made
  // of — heavy plate has the most, a sensor mast almost none — and a hit spends
  // the plating it actually landed on. So a flank stripped of armour is a flank
  // that is open, shooting the bow is a decision, and the heavy-plate ricochet
  // that was already computed per module finally agrees with a pool that is
  // per module too.
  //
  // `armor` and `armor_max` stay as the totals, because the HUD, the upgrade
  // path and the bridge all read them: `armor` is the sum over the modules that
  // are still there and `armor_max` is the ship's budget, so a plate shot off
  // is armour the ship does not get back.
  float armor_mod[HF_MOD_MAX];
  float armor_mod_max[HF_MOD_MAX];
  float armor, armor_max;

  // Shield behaviour. `shield_delay` is seconds until regeneration resumes,
  // `shield_hit` decays from one on every hit that lands on the shield, and
  // `shield_break` decays from one when the shield collapses — all three drive
  // the bubble rather than the numbers.
  float shield_delay;
  float shield_hit;
  float shield_break;
  uint8_t shield_state;

  // The ripples currently travelling across the bubble, newest first. A ring
  // rather than a queue: an old ripple being overwritten mid-flight is
  // invisible next to the newest one, and it costs no allocation.
  hf_shield_ripple ripples[HF_SHIELD_RIPPLES];
  uint8_t ripple_cursor;

  uint8_t hp[HF_MOD_MAX];
  // What each module's hit points were when this hull was fitted — the ceiling
  // `hp` is measured against. Kept because the design's own `hp_max` is only the
  // table row: a run's upgrades scale a module up, and an interface that divided
  // by the table would show a ship at a hundred and ten per cent of its hull.
  uint8_t hp_ceil[HF_MOD_MAX];
  uint8_t alive[HF_MOD_MAX];
  int n_alive;
  // The module count the last structural check was made at. Connectivity is the
  // only thing that can change when a module dies, so the flood runs when that
  // number moves and not once per tick per hull.
  int structural_stamp;

  // Visible damage on the modules that are still there. Two bytes each:
  //
  //   dmg_marks  one bit per octant of the cell, for the directions hits have
  //              come in from. The char pattern is drawn from this, so soot
  //              lands where the fire is coming from rather than uniformly.
  //   dmg_vis    the state that was last *drawn*: damage tier, how chewed the
  //              plate is, and the live hit counter that feeds it. Kept so a
  //              rebuild happens when the picture changes, not on every round.
  //
  // 512 bytes a ship, which is what "the artwork degrades" costs. The
  // alternative — re-baking per hit — is the one thing this model cannot
  // afford on a screen with sixty hulls on it.
  uint8_t dmg_marks[HF_MOD_MAX];
  uint8_t dmg_vis[HF_MOD_MAX];

  // Private artwork with the dead modules cut out. Created lazily, because a
  // ship that dies before taking structural damage never needs one.
  hf_sprite *damaged;
  bool dirty;
  // How many times the artwork has been rebuilt. Counted because "does not
  // rebuild once per hit" is a claim about cost, and a claim about cost that
  // nothing measures is a hope.
  uint32_t rebuilds;

  // Fire, per module. Until this existed, "on fire" was a number on the hull:
  // it made smoke and it told the player the wreck was about to come apart, and
  // it did nothing at all. A fire that spreads along the module graph, eats hit
  // points, and sets off what it reaches turns a hull that has been hurt into a
  // hull that is *going*, which is the difference between a health bar and a
  // ship coming apart.
  //
  //   fire   intensity 0..255. Grows where plates are torn open, spreads to
  //          whatever is next to it, and dies down when there is nothing left
  //          to burn.
  //   cook   a fuse, in hundredths of a second, for the modules that go off when
  //          they burn — fuel, magazines, the reactor. Deterministic: a burning
  //          magazine has a known number of seconds left, which is what makes
  //          "get clear of it" a decision the player can make.
  //
  // Nothing here draws from the battle's RNG. Fire is a consequence of where the
  // damage is, not a roll, so a fight can be reasoned about and a change to the
  // smoke cannot move it.
  uint8_t fire[HF_MOD_MAX];
  uint8_t cook[HF_MOD_MAX];
  float fire_carry; // fractional hit point of burn damage, so a rate can be a rate
  float spread_acc; // and the same idea for a fire crossing into the next module
  float decay_carry; // and for a fire dying down, which is a rate like any other
  uint8_t n_fires;

  // What the engines and the manoeuvring thrusters are doing right now, 0..1,
  // as opposed to what the helm asked for.
  //
  // This is the whole of "the ships must be heavy": a command is not a velocity.
  // The main drive spools up towards the commanded throttle and spools down when
  // it is let go, and the thrusters answer the stick the same way, so a hundred-
  // metre hull takes seconds to get going, coasts when the throttle is closed,
  // and does not stop turning on the frame the key comes up. Both sides of the
  // fight run on these two numbers, which is why they live on the ship and not
  // in the player's input handling.
  //
  // They are also the picture: the plume is drawn from `drive` and the sideways
  // puffs from `steer`, so the flame is the engine's output rather than a
  // decoration proportional to speed — a ship coasting at full speed with the
  // throttle closed shows no flame at all, and one that is still winding up
  // shows fire before it has moved anywhere.
  float drive;  // 0..1, the main engines
  float steer;  // -1..1, the manoeuvring thrusters: negative is to port

  float flash;    // 1 on the tick of a hit, decaying — drives the white flash
  float burn;     // 0..1, how badly the hull is on fire
  float burn_emit; // smoke accumulator, so burning costs particles at a rate
  float fire_emit; // and the same for the fire standing in the torn plates
  int burn_from;  // module the fire is worst at, or -1
  float fuse;     // seconds left before a hull that has lost its structure goes
  uint8_t breaking; // hf_catastrophe queued: what it will do when the fuse ends
  bool destroyed;
} hf_ship;

// The share of a hit that intact plating stops. It was a half when armour was
// one pool for the whole ship; local plating is more fragile than a pool by
// nature — focused fire strips one plate and then arrives whole, where the pool
// halved every hit from anywhere until it was empty — and measured, that
// fragility was worth about a third of the player's life: the idle bot went from
// surviving a full run to dying in nineteen seconds. Sixty per cent on a whole
// plate, nothing on a stripped one, brings the ship-wide effect back to roughly
// where the pool had it while keeping the part that makes the model
// interesting.
#define HF_ARMOR_MITIGATION 0.50f

// How fast the engines and the manoeuvring thrusters answer the helm, in units
// of "fraction of the way to the commanded setting per second".
//
// A rate rather than a delay, and scaled by the hull: a fighter's drive is at
// full within a fifth of a second, a capital's takes about a second and a half,
// which is the difference the reference frames are made of — their cruiser takes
// seconds to work up to speed and seconds to lose it, and that lag *is* the
// weight. The numbers are per size class and go through hf_ship_spool below.
float hf_ship_spool(const hf_ship_design *d);

// And one step of that answer: `cur` moved towards `want` without overshooting,
// winding up at `rate` per second and shutting down three times faster. Both the
// main drive and the thrusters are integrated with this one function, so the two
// cannot drift apart in how heavy they feel.
float hf_ship_spool_step(float cur, float want, float rate, float dt);

// How much of its manoeuvring authority a hull still has, 0..1.
//
// A hull with no RCS modules returns 1, which is every generated hull: they have
// no manoeuvring thrusters to lose, and a default of "nothing left" would leave
// the entire procedural roster unable to turn.
//
// The floor is a half rather than zero, and that is a decision about what a
// damaged ship is. A hull that stops answering the stick is not a damaged ship,
// it is a cutscene, and the last thruster on a ship is worth more than its share
// for the same reason a last round is.
float hf_ship_manoeuvre(const hf_ship *s);

void hf_ship_attach(hf_ship *s, const hf_ship_design *d, float x, float y, float rot);
void hf_ship_detach(hf_ship *s);
// Restores full durability, keeping the design, the position and the velocity.
// Test seam: see damage.c. Kills one module and rebuilds, no damage model.
void hf_ship_kill_module_for_test(hf_ship *s, SDL_Renderer *ren, int idx);
// Test seam: sets a module alight, so a fire can be measured without first
// arranging the hit that would have started it.
void hf_ship_ignite_for_test(hf_ship *s, int idx, float strength);

// Armour, recomputed from the modules: the sum over the living, and the share
// each module gets from the ship's budget. Called by the damage paths; exposed
// because the tests measure it.
void hf_ship_refresh_armor(hf_ship *s);
void hf_ship_distribute_armor(hf_ship *s);

// How much of the hull is on fire, 0..1. For the HUD and for the tests.
float hf_ship_fire_fraction(const hf_ship *s);

// How well one of a hull's systems is doing, 0..1: the mean condition of the
// modules of that kind that are still there, or 0 when the hull has none.
//
// This is what "a damaged ship works worse" is made of. A wrecked gun mount, a
// reactor that has been shot up, a flight deck full of holes: the module is
// still there, so nothing in the game treats it as lost, and until this existed
// nothing treated it as *hurt* either — a hull at one per cent of its hit points
// fired exactly as well as a new one right up to the moment it came apart.
float hf_ship_system_health(const hf_ship *s, uint8_t kind);

// ── what an elemental round does where it lands ──────────────────────────────
//
// The collision layer knows a round and a hull, not a gun: these take world
// coordinates and find the module themselves, which is the same lookup the hit
// that just happened used.
//
// Sets the module at (wx, wy) alight. Returns false when there was nothing
// there to burn.
bool hf_ship_ignite_at(hf_ship *s, float wx, float wy, float strength);
// Fragments into the hull beside the impact: a little damage to the modules
// around it, and a plate knocked loose. Returns how many modules it touched.
int hf_ship_shrapnel_at(hf_ship *s, SDL_Renderer *ren, float wx, float wy, float amount);
// An arc into the next module along from the impact. Returns the module it
// found, or -1.
int hf_ship_arc_at(hf_ship *s, SDL_Renderer *ren, float wx, float wy, float amount);

void hf_ship_heal(hf_ship *s);

// Seconds of quiet before a shield starts coming back. Long enough that losing
// it matters, short enough that it is not a death sentence.
#define HF_SHIELD_REGEN_DELAY 3.2f
// And the longer one after a shield actually collapses.
#define HF_SHIELD_BREAK_DELAY 6.5f

// How long a hull whose structure has failed has left. Long enough to read as
// "this ship is going" and to be worth turning to watch, short enough that it
// is not a second fight.
#define HF_BREAK_FUSE 1.15f

// Advances the shield: decay the flash timers, count the delay down, and put
// points back once it has elapsed. Called once per tick by whoever owns the
// ship, because only the owner knows the regeneration rate.
void hf_ship_tick_shield(hf_ship *s, float dt, float regen_per_second);

// True when this ship should be drawn with a shield bubble.
bool hf_ship_shield_visible(const hf_ship *s);

// Multiplies the module hit points and the shield and armour pools. Elites and
// the run's difficulty curve both need a tougher version of an existing hull,
// and regenerating a whole design for that would mean a texture per variant.
void hf_ship_scale(hf_ship *s, float module_mul, float shield_mul, float armor_mul);

// Applies damage at a world point. Returns what it broke, including any
// groups that were cut loose but have not been removed yet.
//
// `pen` is how well the round defeats heavy plate (see hf_pen_class), and the
// deflection roll comes from `rng` — the caller's stream, never a private one,
// because a screenshot has to be reproducible and a run has to be replayable.
// `rng` may be NULL, in which case heavy plate simply takes the damage.
hf_hit_result hf_ship_damage(hf_ship *s, SDL_Renderer *ren, float wx, float wy, float amount, float dirx, float diry,
                             hf_rng *rng, uint8_t pen);

// Advances what a damaged hull does on its own: burns, smokes, and comes apart
// when its structure is gone. Returns a result describing anything that came
// off this tick, which is usually nothing. Call once per tick per ship, in the
// same place the shield is ticked.
//
// This is where a ship that is *about* to fail becomes legible: the fuse is a
// state the player can watch burn rather than an instant that happens between
// two frames.
hf_hit_result hf_ship_tick(hf_ship *s, SDL_Renderer *ren, hf_fx_pool *fx, hf_rng *rng, float dt);

// Erases the reported chunks from the hull. Call this after their sprites have
// been cut out, never before.
void hf_ship_remove_chunks(hf_ship *s, SDL_Renderer *ren, const hf_hit_result *r);

// The visible damage tier of a living module (hf_damage_tier). Exposed for the
// tests and for anything that wants to know how close a plate is to failing.
int hf_ship_module_tier(const hf_ship *s, int idx);

// The hash the damage renderer uses for every irregularity it draws — the shape
// of a bore, where a soot patch's lobes fall, which way a split runs.
//
// Static inline in the header, and the single source of it, because the GPU
// spike has to bake the same numbers into a texture: GLSL has no 64-bit
// integers, so a shader cannot compute these for itself, and a second
// implementation that drifted by one constant would put a different hole in
// every plate while still looking plausible.
static inline uint32_t hf_mod_hash(uint64_t seed, int idx) {
  uint64_t h = seed ^ ((uint64_t)idx * 0x9e3779b97f4a7c15ULL);
  h ^= h >> 33;
  h *= 0xff51afd7ed558ccdULL;
  h ^= h >> 33;
  return (uint32_t)h;
}

// The artwork to draw: the damaged copy once modules have been lost, the
// shared design sprite until then.
const hf_sprite *hf_ship_sprite(const hf_ship *s);

bool hf_ship_world_to_local(const hf_ship *s, float wx, float wy, float *lx, float *ly);

// Would something arriving at this world point touch the hull? True when a
// living module is close enough. Because it is the module grid that answers,
// and dead modules have left the grid, a shot aimed at a hole this ship
// already has flies straight through it — which is the destruction model
// paying for itself in the combat layer.
bool hf_ship_hit_test(const hf_ship *s, float wx, float wy, float extra);

// Remaining hull fraction, for health bars and for deciding when a wreck is
// finished.
float hf_ship_hull_fraction(const hf_ship *s);

#endif // HF_DAMAGE_H
