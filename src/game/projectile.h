// projectile.h — everything that flies and hits something.
//
// A flat ring-buffer pool, for the same reason the particle pool is one: fire
// arrives in bursts, the ceiling is known, and a pool that never allocates
// keeps the frame time flat. When it saturates the oldest shot is recycled —
// it was going to expire in a few hundred milliseconds anyway.
#ifndef HF_PROJ_H
#define HF_PROJ_H

#include "engine/core.h"
#include "engine/gfx.h"
#include "game/fx.h"

#define HF_PROJ_MAX 2048

// How large a round is drawn on screen, as a fraction of the collision radius
// that sits next to it in `hf_proj`.
//
// It is here, in the header both renderers already read, because it is the one
// number in the round's appearance that both of them have to agree on and it is
// not a simulation quantity — nothing about a hit changes when this moves. The
// long form of why it exists is in shot_fx.gd; the measurement is in
// docs/reference.md §4. Short form: a round's bright core is already the right
// size and the glow painted around it is not, so the glow is what shrinks.
//
// GDScript gets it from here too, through tools/gen_layout_gd.py — the same
// route the snapshot layout takes, for the same reason, which is that two
// copies of a number drift.
#define HF_PROJ_DRAW 0.45f

// And the same number again for the rounds that are lumps of metal.
//
// The note above fixed the glow around *every* round; the report that followed
// was narrower than that — "сделай кинетические боеприпасы меньше" — so the
// kinetic styles are shrunk a second time and the energy ones are left where the
// measurement put them. The difference is not cosmetic: an autocannon round, a
// railgun slug and a point-defence needle are the three things a fight is mostly
// made of, and at 0.45 they still read as glowing pills rather than as tracers,
// which is what hid the hulls they were crossing.
//
// Kinetic here means "the round is a solid": the plain bullet and shell family,
// the needle, and the lance/railgun streak. Plasma, ion, mines and the drone gun
// keep the base scale, because what is drawn for those is the light the round is
// made of rather than the round.
#define HF_PROJ_DRAW_KINETIC 0.30f

typedef enum {
  HF_PROJ_BULLET = 0, // straight and fast: an autocannon round
  HF_PROJ_SLUG,       // drawn as a streak and passes through hulls
  HF_PROJ_SHELL,      // slow, and bursts on impact
  HF_PROJ_MISSILE,    // steers toward its target
  // A bolt of light. There is nothing solid in it: heavy plate has nothing to
  // turn away and nothing to ricochet, so it arrives and it burns. It is drawn
  // as a filament rather than as a streak, which is what separates it from a
  // tracer at a glance.
  HF_PROJ_BOLT,
  HF_PROJ_KIND_COUNT
} hf_proj_kind;

// What a round looks like in flight, beyond its kind.
//
// Kind alone stopped being enough once a dozen weapons had to be told apart
// with no HUD: an ion lance, a plasma bolt and a point-defence needle are all
// "a bullet" to the collision code and nothing like each other to the eye. The
// style rides on the round because the round is the only thing that still
// knows which weapon fired it — and it is deliberately not a weapon id, so the
// renderer does not have to own a copy of the weapon table to draw a tracer.
typedef enum {
  HF_PROJ_STYLE_PLAIN = 0,
  HF_PROJ_STYLE_NEEDLE, // thin, very fast, barely there
  HF_PROJ_STYLE_LANCE,  // a long streak with a bright head
  HF_PROJ_STYLE_BLOOM,  // plasma: a ball of light that swells as it flies
  HF_PROJ_STYLE_ARC,    // ion: a filamented bolt, not a streak
  HF_PROJ_STYLE_CHARGE, // a mine: dark, blinking, waiting
  HF_PROJ_STYLE_DRONE,  // an escort's gun: small, cool, green
  HF_PROJ_STYLE_COUNT
} hf_proj_style;

// Which of the two scales above this round is drawn at. Here rather than in each
// renderer: "is this round a lump of metal or a piece of light" is a question
// about the style, and the style is declared in this file — a renderer that
// answered it for itself would be answering it differently within a week.
static inline float hf_proj_draw_scale(int style) {
  switch (style) {
    case HF_PROJ_STYLE_PLAIN:
    case HF_PROJ_STYLE_NEEDLE:
    case HF_PROJ_STYLE_LANCE:
      return HF_PROJ_DRAW_KINETIC;
    default:
      return HF_PROJ_DRAW;
  }
}

typedef struct {
  bool alive;
  float x, y;
  // Where it was at the start of this tick. Collision is tested along the
  // segment, not at the end point: a shell travelling 25 units a tick steps
  // clean over a hull that is only 8 units across, which is why the first
  // version of this had guns that fired constantly and hit almost nothing.
  float px, py;
  float vx, vy;
  float life;
  // What `life` was at the muzzle. Carried so the renderer can fade a round out
  // over the last part of its flight instead of letting it vanish between one
  // frame and the next — see the note on HF_SP_LIFE in the bridge layout. It is
  // not used by anything in the simulation.
  float life_max;
  float damage;
  float radius;   // collision radius against a hull
  float blast;    // area-of-effect radius; 0 means a single point hit
  float homing;   // turn rate in radians per second; 0 means none
  float spin;     // visual roll, for missiles
  // Radians per second the heading turns. Drawn once at spawn from the
  // volley's seeded stream, so a drifting round is still a deterministic one:
  // dispersion is decided when the gun fires, not when the round flies.
  float drift;
  int8_t pierce;  // how many more hulls it can pass through
  int8_t from_player;
  // How many times this round has been turned away by a hull. Zero for
  // everything the weapons table fires; the collision layer is what sets it,
  // because only that layer knows what the round met. It lives here rather
  // than in the battle layer's own state because a round that has bounced
  // stops being somebody's round — it is tested against its own side — so the
  // flag has to travel with the projectile, not with the pool.
  int8_t bounced;
  // Which row of the weapon table fired it.
  //
  // The round needs this because one weapon behaves differently against one
  // kind of target: a flak shell bursts near an aircraft instead of having to
  // touch it. Everything else about a round is already in the fields above —
  // damage, radius, blast, style — and this is the same idea: a fact about the
  // shot that the collision layer cannot infer from the shape of it.
  uint8_t weapon;
  // Which elemental mods the gun was carrying when it fired: the collision
  // layer resolves a hit, and it has no way to look up a gun. Bits are
  // HF_WMOD_BIT_*, and zero for an ordinary round.
  uint8_t mods;
  uint8_t kind;
  uint8_t style;  // hf_proj_style
  int16_t target; // enemy index a homing round is chasing, or -1
  SDL_FColor color;
} hf_proj;

typedef struct {
  hf_proj items[HF_PROJ_MAX];
  int live;
  int cursor;
  uint64_t fired;
} hf_proj_pool;

void hf_proj_pool_init(hf_proj_pool *p);
void hf_proj_pool_clear(hf_proj_pool *p);

// Takes a copy of the prototype and returns the live slot, or NULL if the
// pool refused it. Callers that need to remember the slot (a homing round
// whose target dies) should keep the pointer rather than the index.
hf_proj *hf_proj_spawn(hf_proj_pool *p, const hf_proj *proto);

// Moves and ages every round, turning the ones that carry a drift and leaving
// whatever the round leaves behind — missile exhaust, the smoke a shell drags,
// the light a plasma bolt sheds.
//
// `fx` may be NULL, in which case rounds fly exactly as they always did.
// The trails are emitted in this pass rather than in one of their own because
// this loop already visits every live round: a separate pass had to find them
// first, and finding them meant walking the whole 2048-slot pool every tick
// that anything at all was in the air. That measured as most of the cost of an
// otherwise empty tick, which is a silly price for smoke.
void hf_proj_tick(hf_proj_pool *p, hf_fx_pool *fx, hf_rng *rng, float dt);

#endif // HF_PROJ_H
