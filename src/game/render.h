// render.h — turns world state into pixels. Reads the world, never writes it.
#ifndef HF_RENDER_H
#define HF_RENDER_H

#include "engine/gfx.h"
#include "game/battle.h"
#include "game/meta.h"
#include "game/sandbox.h"
#include "game/world.h"

// Draws one complete frame: deep space, ships, effects, then the HUD on top.
void hf_render_frame(hf_gfx *g, const hf_world *w);

// The destruction sandbox: hulls under fire, wreckage in flight, and the
// counters that say how much of the structure has come apart.
void hf_render_sandbox(hf_gfx *g, const hf_sandbox *s);

// The run: the player's ship, the swarm, the guns, and the HUD that reports
// them. Once the run has ended this draws the summary over the top instead.
void hf_render_battle(hf_gfx *g, const hf_battle *b, const hf_meta *meta, uint64_t earned);

// The screen between runs: which hull, and what the carrier has been fitted
// with.
void hf_render_hangar(hf_gfx *g, const hf_meta *meta, int cursor, float time);

// The application icon: a generated hull, rendered by the game's own code.
void hf_render_icon(hf_gfx *g, uint64_t seed);

// A contact sheet of hulls on a neutral backdrop, with no HUD and no
// starfield to hide behind. This is the view used to judge ship art, and in
// milestone 1 it becomes the generator's proof sheet.
void hf_render_ship_preview(hf_gfx *g, uint64_t seed);

// The nine named hulls, one to a cell, each captioned with what it is and what
// the grid inside it came out as. Same idea as the ship preview and a
// different subject: that sheet reviews what the generator does with a seed,
// this one reviews what was drawn by hand.
void hf_render_named_parade(hf_gfx *g);

// Small bits of out-of-world status the HUD reports. Set from main().
void hf_render_set_fps(float fps);
void hf_render_set_label(const char *label);

// Drops every cached, seed-derived piece of artwork. Called when the seed or
// the framebuffer size changes.
void hf_render_reset(void);

#endif // HF_RENDER_H
