// strike.h — the small craft a hangar launches, and the point defence that
// exists to shoot them down.
//
// This is deliberately *not* the drone bay. A drone is a weapon that happens to
// be drawn as a little craft: it orbits its owner for as long as the weapon is
// fitted, and losing one costs nothing but a cooldown. A strike craft is
// launched, flies out on its own, attacks, and is gone — out of fuel or in
// pieces, and it does not come back. That difference is the whole feature, so it
// gets its own pool instead of a flag on the drone array.
//
// One pool serves both sides, because both sides launch them. The owner flag is
// the only thing that differs between a wing of interceptors and a wing of
// bombers, and two arrays that have to agree about who is winning is how a game
// ends up with player craft shooting each other.
//
// The counterplay is a module. Launches are counted from the *living* hangar
// cells of the hull that carries them, every time a launch comes due, so a
// carrier whose flight deck has been shot off stops launching — and that falls
// out of the code rather than being a rule anybody has to remember.
#ifndef HF_STRIKE_H
#define HF_STRIKE_H

#include "engine/core.h"
#include "engine/gfx.h"
#include "game/damage.h"
#include "game/enemy.h"
#include "game/fx.h"
#include "game/projectile.h"

// A fixed pool, sized against the frame budget rather than against how many
// aircraft a carrier would like to have. Two sides of a dozen each is already
// more small craft than a player can read on one screen, and a swarm nobody can
// read is worse than no swarm at all.
#define HF_STRIKE_MAX 32
#define HF_STRIKE_SIDE_MAX 12
// One launch puts up one craft per living deck, to this many. Three decks is a
// carrier putting up a wing; a single-deck picket puts up one aircraft.
#define HF_STRIKE_WING_MAX 3
// Seconds between launch events, whatever the hull: the decks decide the size of
// the wing, not how often the ship can fly it off.
#define HF_STRIKE_LAUNCH_INTERVAL 5.0f

// Hit points, which is what makes an aircraft a decision rather than a
// formality: one autocannon round (7) no longer removes it, and a flak burst
// that connects does. Before this it was seven, exactly one round, and a wing
// that a single gun deleted without the player having to aim — measured, a
// craft aimed at with no lead at all died inside 2.5 seconds to either gun.
#define HF_STRIKE_HP 10.0f
// Small on purpose, and it is the whole of "hard to hit because of their size":
// a round is 2.5 to 4 units across, so at five the window is barely wider than
// the round. Nine was a fighter-sized hull that any sweeping burst caught.
#define HF_STRIKE_RADIUS 5.0f
// How near a flak shell has to pass before it bursts.
//
// This is what makes flak the answer to aircraft rather than merely another gun.
// Measured with a tracking aim and no lead, a flak burst landed 4.6 damage a
// second on a weaving craft and an autocannon 7.0: the cone threw most of its
// pellets wide at the range an aircraft is fought at. A proximity fuse changes
// the question from "did the shell touch a five-unit target" to "did it get
// close", which is what a flak shell is for — and it applies to aircraft only:
// a hull still has to be hit by the round itself.
#define HF_STRIKE_FLAK_FUSE 26.0f
// Faster than the player's 260 and faster than any hull in the game, which is
// what an aircraft is for: a wing that cannot catch a running ship is a wing
// that only ever fights what chooses to stay. Measured at 330 the craft could
// not close on a duel bot at all — 480 units and falling behind.
#define HF_STRIKE_SPEED 420.0f
#define HF_STRIKE_TURN 4.6f
// Seconds of fuel. A craft that runs out heads for home rather than blinking out
// of existence: a wing that leaves is a thing the player can watch happen.
#define HF_STRIKE_LIFE 12.0f
#define HF_STRIKE_DEPART 2.2f
// How long a craft spends flying straight out of the deck before it starts
// fighting. Long enough to read as a catapult stroke rather than as a spawn, and
// short enough that a wing is not still forming up when the fight is over: at
// 0.9 the aircraft spent most of a second crossing the screen sideways, and a
// staged frame of a carrier under attack showed a wing that had not arrived.
#define HF_STRIKE_CLEAR 0.55f

#define HF_STRIKE_ROUND_SPEED 620.0f
#define HF_STRIKE_ROUND_DAMAGE 3.5f
#define HF_STRIKE_ROUND_CD 0.50f
#define HF_STRIKE_SPREAD 0.045f
#define HF_STRIKE_RANGE 470.0f
#define HF_STRIKE_STANDOFF 150.0f
// How close an aircraft has to be before the ship's ordinary guns answer it
// instead of the hull they were working on. Aircraft are what is shooting at the
// ship, so they come first — but only inside this reach: a gun that abandoned a
// wounded boss for an aircraft on the far side of the field would be a gun the
// player cannot control, and the whole reason to carry point defence is that it
// does not have to be told.
#define HF_STRIKE_ENGAGE 380.0f

typedef struct {
  bool alive;
  bool from_player;
  float x, y, vx, vy, rot;
  float hp;
  float life;     // seconds of fuel left
  float cd;       // seconds until it can fire again
  float clear;    // 1 when it has just left the deck; it flies straight out
  float wobble;   // per-craft phase, so a wing is not a parade
  int16_t target; // enemy slot it is working on; -1 while it hunts the player
  float retarget; // seconds until it looks for a better target
} hf_strike;

typedef struct {
  hf_strike items[HF_STRIKE_MAX];
  int live;
  int live_player;
  int live_enemy;
  // Seconds until each side's decks are next due to fly something off. Counted
  // down every tick and re-armed from the live deck count when it comes due,
  // which is what makes a dead hangar stop the launches.
  float due[2];
  // Point defence on a hull that has no weapon slots to put it in: one timer per
  // enemy slot. A stale value after a slot is recycled costs a fraction of a
  // second, which is cheaper than tracking hull identity for a cosmetic delay.
  float pd_cd[HF_ENEMY_MAX];
  uint64_t launched;
  // The same count, split by whose deck it left. One pool serves both sides on
  // purpose — the aircraft are the same object whoever launched them — but "did
  // that carrier launch anything" is a question about one side, and a shared
  // total cannot answer it once the player's own hull has decks.
  uint64_t launched_player, launched_enemy;
  uint64_t lost;
  uint64_t intercepted;
} hf_strike_pool;

// Everything this layer needs from the battle it is in. One struct rather than
// eight arguments, and read-mostly on purpose: strike craft own their own pool
// and nothing else.
typedef struct {
  const hf_ship *player;
  const hf_enemy_pool *enemies;
  hf_proj_pool *shots;
  hf_fx_pool *fx;
  hf_rng *rng;
  float listener_x, listener_y; // the player, for positional sound
} hf_strike_ctx;

void hf_strike_pool_init(hf_strike_pool *p);

// How many flight decks a hull still has.
//
// A deck is a *run* of adjacent hangar cells, so a hull that has lost half of
// one deck has not lost the deck. Counting modules instead would let a carrier
// with a single cell left fly off a whole wing, which is the opposite of the
// counterplay this feature is built on.
int hf_strike_decks(const hf_ship *s);

// Whether a hull mounts point defence of its own. Derived from the hull class
// rather than from a flag on it, so that no hull can be generated without the
// answer to aircraft and nobody has to remember to fit it: a destroyer and up
// carries the turrets, and everything smaller is what the turrets are for.
bool hf_strike_hull_has_pd(const hf_ship_design *d);

// Flies a wing off a hull right now: one craft per living deck, up to
// HF_STRIKE_WING_MAX, out of the door of each. Returns how many left the deck.
// The tick below is the only caller in the game; this is public because a test
// and a staged screenshot both need a wing in the air without waiting four
// seconds for one.
int hf_strike_launch_wing(hf_strike_pool *p, const hf_strike_ctx *ctx, const hf_ship *carrier, bool from_player);

// The nearest hostile aircraft to a point, with where it is and how fast it is
// going. -1 when there is none inside `range`. The battle layer uses this to let
// ordinary guns answer aircraft; point defence uses its own priority order.
int hf_strike_nearest_hostile(const hf_strike_pool *p, bool from_player, float x, float y, float range, float *ox,
                              float *oy, float *ovx, float *ovy);

// Puts one craft in the air by hand — what a deck does, without the deck.
// Returns its pool index, or -1 when the pool is full. For tests and for
// anything staging a scene: a hangar takes seconds to deliver a wing, and a
// self-test that has to wait for one is a test that measures the wait.
int hf_strike_spawn(hf_strike_pool *p, bool from_player, float x, float y, float rot);

// Advances every deck in the battle and launches when one comes due.
void hf_strike_launch_tick(hf_strike_pool *p, const hf_strike_ctx *ctx, float dt);

// Moves every craft, aims it, and fires when it is in range and pointed.
void hf_strike_tick(hf_strike_pool *p, const hf_strike_ctx *ctx, float dt);

// A round passing through the airspace. `x0,y0 -> x1,y1` is the segment it
// covered this tick, so a fast round cannot step over a nine-unit aircraft.
// Returns true when it hit something, which is the caller's cue to consume it.
//
// `fuse` is how near the round has to pass before it counts — zero for
// everything but flak, which bursts. See HF_STRIKE_FLAK_FUSE.
bool hf_strike_hit_by_round(hf_strike_pool *p, const hf_strike_ctx *ctx, bool from_player, float x0, float y0, float x1,
                            float y1, float radius, float damage, float fuse);

// A blast, for everything that bursts. `from_player` is the side that caused it;
// craft on that side are not touched.
void hf_strike_blast(hf_strike_pool *p, const hf_strike_ctx *ctx, bool from_player, float x, float y, float radius,
                     float damage);

// ── point defence ────────────────────────────────────────────────────────────
//
// The order is the weapon. A point-defence mount shoots at a strike craft first,
// because a craft is the thing that will still be there in ten seconds; then at
// an incoming round slow enough for a turret to track, because a missile that
// arrives is worse than a missile that does not; and only then at a hull, which
// is what the rest of the ship's guns are for.
typedef enum {
  HF_PD_NOTHING = 0,
  HF_PD_CRAFT, // a strike craft of the other side
  HF_PD_ROUND, // a missile or a shell, in the air and inside the envelope
} hf_pd_target;

// The best thing in range to shoot at, with where it is and how fast. Returns
// HF_PD_NOTHING when there is nothing worth a burst, which is the caller's cue
// to fall back to an ordinary hull target.
int hf_strike_pd_pick(const hf_strike_pool *p, const hf_proj_pool *shots, bool from_player, float x, float y,
                      float range, float *ox, float *oy, float *ovx, float *ovy);

// Brings down at most one incoming round inside the envelope. Returns 1 when
// something came down and writes where, so the caller can draw the burst.
//
// A bullet crosses a 300-unit envelope in a third of a second: too fast for a
// turret to traverse onto and too small to lead. A missile or a mortar shell
// crosses it in a second or more, which is the whole reason point defence is
// worth fitting. Bullets are therefore not on this list, and saying so here is
// cheaper than discovering it in a balance run.
int hf_strike_pd_intercept(hf_strike_pool *p, const hf_strike_ctx *ctx, bool from_player, float x, float y,
                           float range, float *ix, float *iy);

// The point defence a large hull mounts by itself. Runs every hull that has one,
// which is why it is one call in the battle tick rather than a line in the enemy
// loop.
void hf_strike_pd_tick(hf_strike_pool *p, const hf_strike_ctx *ctx, float dt);

#endif // HF_STRIKE_H
