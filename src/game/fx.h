// fx.h — the particle pool: sparks, smoke, embers and flashes.
//
// Deliberately a flat ring buffer rather than a list with allocation. Damage
// events arrive in bursts (a hit can shear off a whole section), the field can
// already hold hundreds of debris bodies, and a pool that never allocates and
// never grows keeps the frame time flat no matter how violent the moment is.
#ifndef HF_FX_H
#define HF_FX_H

#include "engine/core.h"
#include "engine/gfx.h"

#define HF_FX_MAX 4096

// How large a flash has to be, in world units, before it gets the camera's star
// flare: a long horizontal streak and a shorter vertical spike.
//
// The flare is not part of the explosion — it is the lens failing to render one
// — and putting it on every flash would put it on every muzzle. The size of the
// explosion is the right test and the size of the image on screen is not: the
// threshold is a statement about what happened, so zooming the camera in should
// not turn a rifle shot into a star. A capital hull going up crosses this with
// room to spare; a shell going off is an order of magnitude below it.
#define HF_FX_FLARE_MIN 60.0f

typedef enum {
  HF_FX_SPARK = 0, // fast, bright, short — weapon impacts on metal
  HF_FX_SMOKE,     // slow, dark, expanding — wreckage and fires
  HF_FX_EMBER,     // glowing, drifting — the trail a burning hulk leaves
  HF_FX_FLASH,     // one bright puff, no motion — an explosion core
  HF_FX_BLOOD,     // heavy, dark, wet — what comes out of a living ship
  HF_FX_ICHOR,     // the glowing kind, for the parts that were still alive
  // A tongue of fire standing in a plate that was torn off. Long-lived and
  // re-lit rather than one puff: it is the fire itself rather than the flash of
  // a hit, and it is what the hole is left with once the sparks have gone.
  HF_FX_FIRE,
  HF_FX_FLARE,     // the lens star of an explosion: light the camera invented
  // Not a kind: the number of them. A harness that tallies particles by kind
  // needs the bound, and a literal 7 in the harness is a bound that stops being
  // true the next time a kind is added.
  HF_FX_KIND_COUNT,
} hf_fx_kind;

typedef struct {
  float x, y, vx, vy;
  float life, life_max;
  float size;
  float growth; // how much the radius changes over its life
  float drag;
  uint8_t kind;
  SDL_FColor color;
} hf_fx;

typedef struct {
  hf_fx items[HF_FX_MAX];
  int live;
  int cursor; // next slot to overwrite; the oldest particle loses
} hf_fx_pool;

void hf_fx_init(hf_fx_pool *p);

// A directional spray, used when something is shot.
void hf_fx_sparks(hf_fx_pool *p, hf_rng *rng, float x, float y, float dirx, float diry, int n, float speed,
                  SDL_FColor color);

// A drifting cloud, used for wreckage and for modules that are on fire.
void hf_fx_smoke(hf_fx_pool *p, hf_rng *rng, float x, float y, int n, float speed, float size);

// A cloud that outlives what made it.
//
// The plain smoke lives between one and two and a half seconds, which is right
// for a burning hull and wrong for an explosion: the flash is over in a
// sixth of a second and the smoke that is supposed to be all that is left of
// it has to still be there afterwards. `life_mul` stretches it.
void hf_fx_smoke_long(hf_fx_pool *p, hf_rng *rng, float x, float y, int n, float speed, float size, float life_mul);

// An expanding front: `n` fragments on a circle, all thrown outward.
//
// This is the difference between a puff and an explosion. A blast drawn as one
// flash plus a random cloud has no size — it is bright in the middle and gone
// at the edges. A ring of fragments placed on the blast's own radius and given
// outward velocity draws the edge of the thing and moves it outwards, which is
// what the eye reads as a front.
void hf_fx_ring(hf_fx_pool *p, hf_rng *rng, float x, float y, float radius, int n, float speed, SDL_FColor color,
                bool hot);

// A ball of light that swells and fades, for plasma and for anything else that
// should bloom rather than streak. Built from a few overlapping flashes at
// different growth rates so the falloff is soft rather than a hard disc.
void hf_fx_bloom(hf_fx_pool *p, hf_rng *rng, float x, float y, float radius, SDL_FColor color, int layers);

// The flash of a hit landing: one bright puff, gone in a tenth of a second,
// in whatever colour the thing that was hit answers to.
void hf_fx_impact(hf_fx_pool *p, hf_rng *rng, float x, float y, SDL_FColor color, float size);

// The bright core of an explosion, plus its expanding front, its fragments and
// the smoke that outlives all of it.
void hf_fx_blast(hf_fx_pool *p, hf_rng *rng, float x, float y, float radius, int strength);

// A single module coming apart: a flash, a handful of fragments, and no cloud.
//
// The full blast is for a ship dying. Using it for every module would fill the
// pool and the screen with smoke, and the point of these is that a hull under
// fire is visibly being chewed apart rather than merely losing hit points.
void hf_fx_mini_blast(hf_fx_pool *p, hf_rng *rng, float x, float y, float radius, bool flesh);

// What a hit throws, decided in one place.
//
// This exists because the decision was made twice — once in the battle and
// once in the destruction sandbox — and only one of them learned about
// materials. The result was a flesh-and-blood feature that worked in the game
// and silently did nothing in the only mode built to demonstrate it. Anything
// that resolves a hit calls this.
//
// `destroyed` separates a wound from a graze. A hit that takes a module out
// throws a great deal more than one that only scars it — but both throw
// something, because a hit with no feedback at all is indistinguishable from a
// miss, and the first version of this emitted nothing unless a module died.
void hf_hit_effects(hf_fx_pool *p, hf_rng *rng, bool flesh, bool shield_up, bool destroyed, float x, float y,
                    float dirx, float diry);

// Blood: a wet spray thrown away from the wound, heavier and slower than
// sparks and pulled down by the ship's own drift, so it arcs rather than
// sprays in a line. `glow` picks the ichor variant for living cores.
void hf_fx_blood(hf_fx_pool *p, hf_rng *rng, float x, float y, float dirx, float diry, int n, float speed,
                 bool glow);

void hf_fx_tick(hf_fx_pool *p, float dt);

#endif // HF_FX_H
