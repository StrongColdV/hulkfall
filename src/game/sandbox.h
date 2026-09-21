// sandbox.h — the destruction sandbox.
//
// Milestone 2's whole reason to exist is the moment a wing comes off, so it
// gets its own mode rather than waiting for the combat layer to be built
// around it. A test weapon walks a cutting line across a hull, the hull comes
// apart section by section, and the wreckage is left tumbling in the frame.
//
// Everything here is driven by the tick counter and the run's RNG, so a
// headless `--sandbox --shot` reproduces exactly the same demolition as the
// interactive one — which is what makes it a test and not just a demo.
#ifndef HF_SANDBOX_H
#define HF_SANDBOX_H

#include "engine/core.h"
#include "engine/gfx.h"
#include "game/damage.h"
#include "game/debris.h"
#include "game/fx.h"

#define HF_SANDBOX_SHIPS 6

typedef struct {
  uint64_t seed;
  hf_rng rng;
  uint64_t tick;
  float time;

  hf_ship_design designs[HF_SANDBOX_SHIPS];
  int n_designs;
  hf_ship ships[HF_SANDBOX_SHIPS];

  hf_debris_pool debris;
  hf_fx_pool fx;

  int target;
  float respawn[HF_SANDBOX_SHIPS];

  // Statistics the HUD reports, so the feature can be measured and not only
  // admired.
  uint64_t shots;
  uint64_t mods_destroyed;
  uint64_t chunks_detached;
  uint64_t ships_lost;
  uint64_t ricochets;
  uint64_t non_penned;
  uint64_t detonations;

  float shake;
  float flash;

  // Where the shot landed last, so the renderer can draw the beam that made
  // it. Without a visible weapon the holes appear by magic.
  float aim_x, aim_y;
  float shot_age;

  // The camera follows the current victim. A sandbox that shows five ships
  // from far away shows no destruction at all.
  float cam_x, cam_y;
  float zoom;
} hf_sandbox;

bool hf_sandbox_init(hf_sandbox *s, SDL_Renderer *ren, uint64_t seed, bool organic_only);
void hf_sandbox_free(hf_sandbox *s, SDL_Renderer *ren);
void hf_sandbox_tick(hf_sandbox *s, SDL_Renderer *ren, float dt);

#endif // HF_SANDBOX_H
