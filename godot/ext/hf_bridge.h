// hf_bridge.h — the seam between hulkfall's simulation and Godot.
//
// The whole port rests on one idea: the simulation is already written, already
// deterministic and already tested, so it is not rewritten. It runs exactly as
// it does in the standalone binary — same fixed 60 Hz tick, same seeded RNG —
// inside an SDL *software* renderer that has no window and never presents
// anything. That renderer exists only because the hull artwork is baked with
// SDL's drawing primitives, and baking is what makes a ship a ship.
//
// What crosses into Godot is not a framebuffer. It is a description of the
// scene — where everything is, what it is, and which baked sprite it wears —
// plus the baked sprites themselves, as raw pixels. Godot then draws all of it
// with its own renderer, which is the entire point of the exercise: real
// shaders, real glow, real additive light, on hardware, instead of the
// accumulate-and-downsample trick a shader-less SDL_Renderer forces.
//
// Two rules keep the seam honest:
//
//   * Nothing here draws. Not one call into render.c.
//   * Everything here is plain data. No Godot types reach this file, so the
//     bridge can be compiled and exercised without Godot at all.
#ifndef HF_BRIDGE_H
#define HF_BRIDGE_H

#include <stdbool.h>
#include <stdint.h>

#include "engine/gfx.h"
#include "engine/snd.h"
#include "game/battle.h"

// ── the snapshot ─────────────────────────────────────────────────────────────
//
// A frame is sent as two flat arrays of numbers rather than as objects. Godot
// is on the other side of a C ABI: every object would be a heap allocation, a
// refcount and a type check, several hundred times a frame. Numbers are a
// struct copy. The arrays are preallocated by the caller and filled in place,
// so a frame costs no allocation at all on either side.

// Bumped whenever the layout below changes, so a stale script fails loudly
// instead of reading floats as if they were something else.
#define HF_SNAP_VERSION 10

// The float buffer is written in this order, and the reader walks it in the
// same order: header, camera, stats, ships (count in the header), shots, fx,
// debris, shocks, shotfx, drones, loot, and finally one ripple record per ship.
// Every section after the stats is a running sum of counts × strides, so the
// order here is the layout.

// Floats per section. The header carries the counts, so the reader can walk
// the buffer without knowing how many of anything there were.
#define HF_SNAP_HEADER 18
#define HF_SNAP_CAMERA 8
// The stats block: everything the interface needs that is not the world. It is
// written by hf_bridge.c in the order of HF_SS_*, and the sections after it are
// a running sum of counts and strides — so this number and that enum have to
// agree, and a field added to one and not the other shifts every ship in the
// snapshot. That is not a crash: the client reads ship records out of the stats
// block and draws a world with nothing in it, which is exactly what a missing
// starfield and a blank screen turn out to be.
#define HF_SNAP_STATS 21
#define HF_SNAP_SHIP 26
#define HF_SNAP_SHOT 14
#define HF_SNAP_FX 12
#define HF_SNAP_DEBRIS 9
#define HF_SNAP_SHOCK 8
#define HF_SNAP_SHOTFX 10
#define HF_SNAP_DRONE 6
#define HF_SNAP_LOOT 5
// One shield ripple: where it landed in the hull's own frame, how far through
// its life it is, and how hard. A fixed stride with no count, because the
// section carries HF_SHIELD_RIPPLES records for every ship in the ship section
// — a ship with no shield simply has all of them faded.
#define HF_SNAP_RIPPLE 4

// header[i]
enum {
  HF_SH_VERSION = 0,
  HF_SH_N_SHIPS,
  HF_SH_N_SHOTS,
  HF_SH_N_FX,
  HF_SH_N_DEBRIS,
  HF_SH_N_SHOCKS,
  HF_SH_N_SHOTFX,
  HF_SH_N_DRONES,
  HF_SH_N_LOOT,
  HF_SH_OUTCOME,     // hf_run_outcome
  HF_SH_PAUSED,      // 1 while a card or chest screen owns the frame
  HF_SH_LEVEL,       // index into HF_LEVELS
  HF_SH_GROWTH,      // how many bosses have been killed
  HF_SH_LEVEL_TIME,  // seconds into the current level
  HF_SH_BOSS_ALIVE,  // -1, or the index of a living boss
  HF_SH_ORGANIC,     // 1 when the level's ships are alive
  HF_SH_N_STRIKE,
  HF_SH_N_FLASH,
};

// camera[i]
enum { HF_SC_X = 0, HF_SC_Y, HF_SC_ZOOM, HF_SC_SHAKE, HF_SC_FLASH, HF_SC_TIME, HF_SC_RUN_TIME, HF_SC_BANNER };

// stats[i] — everything the interface needs that is not the world itself.
enum {
  HF_SS_HULL_FRAC = 0,
  HF_SS_SHIELD_FRAC,
  HF_SS_SHIELD_STATE, // hf_shield_state
  HF_SS_ARMOR_FRAC,
  HF_SS_LEVEL, // character level
  HF_SS_XP_FRAC,
  HF_SS_KILLS,
  HF_SS_MODS_DESTROYED,
  HF_SS_CHUNKS,
  HF_SS_BOSSES,
  HF_SS_SURVIVED,
  HF_SS_PHASE_POWER,
  HF_SS_N_WEAPONS,
  HF_SS_PENDING_LEVELS,
  HF_SS_CHESTS,
  HF_SS_ELITES,
  // What the ship has left, in numbers rather than as a bar.
  //
  // The interface has always carried the *fractions* — a bar is a fraction and
  // nothing else — and the question a player asks when the shooting stops is the
  // absolute one: how much hull is left, out of how much. For a hull built out of
  // modules that is the sum over the living ones, which is the ship's hit points
  // in the sense the genre means it, and the shield is its own pool.
  HF_SS_HULL_HP,
  HF_SS_HULL_HP_MAX,
  HF_SS_SHIELD_HP,
  HF_SS_SHIELD_HP_MAX,
  // 1 while levels hand out cards. The experience bar is a promise that a level
  // will ask the player something, and a run with the cards switched off has
  // nothing to ask — so the bar goes with them. See hf_battle.cards.
  HF_SS_CARDS,
};

// ship[i], plus an integer mirror in the int array carrying the sprite handle
// and the flags. Keeping the handle in the int array means it can never lose
// precision to a float, which matters because it is an index.
enum {
  HF_SSH_X = 0,
  HF_SSH_Y,
  HF_SSH_ROT, // degrees, nose towards -Y in sprite space
  HF_SSH_SCALE,
  HF_SSH_TINT_R,
  HF_SSH_TINT_G,
  HF_SSH_TINT_B,
  HF_SSH_TINT_A,
  HF_SSH_SHIELD_STATE,
  HF_SSH_SHIELD_FRAC,
  HF_SSH_HULL_FRAC,
  HF_SSH_FLASH,
  HF_SSH_BURN,
  HF_SSH_SPAWN_ANIM,
  HF_SSH_RADIUS, // half the hull's length, in world units
  HF_SSH_VX,
  HF_SSH_VY,
  HF_SSH_LENGTH,
  HF_SSH_BEAM,         // seconds since it last fired, for a muzzle glow that decays
  HF_SSH_WORLD_PER_PX, // Godot draws the sprite at this many world units per pixel
  HF_SSH_SHIELD_BREAK, // decays from 1 on the tick the emitter goes down
  HF_SSH_SHIELD_MAX,   // 0 for a hull with no emitter: it has no bubble to draw
  // The last second of a hull whose structure has failed, as a fraction of the
  // fuse: 1 on the tick it lights, falling to 0 as it comes apart. 0 means no
  // fuse. Normalised here rather than sent in seconds so the reader does not
  // need a second copy of HF_BREAK_FUSE — the two copies would drift, and the
  // one that drifts is always the one that draws.
  //
  // Without it a hull on its fuse and a hull that is merely on fire are the
  // same frame to the renderer, which leaves the most consequential second in
  // the game to a warm tint: `burn` says how badly a hull is burning, not how
  // long it has. (Measured while writing this: the tick the fuse lights can
  // still report burn below 1, because the hit that lit it sets burn from the
  // hull fraction after hf_ship_tick has already run for that tick.)
  HF_SSH_FUSE,
  // How much of its manoeuvring authority the hull still has, 1 for a hull that
  // never had any. Sent because the loss is invisible otherwise: the sideways
  // plumes are drawn from the hull's lateral velocity, so a ship whose
  // thrusters have all been shot off still throws flame out of the sides and
  // still turns at half rate — the picture and the simulation disagreeing, which
  // is exactly the class of bug this project keeps paying for.
  HF_SSH_MANOEUVRE,
  // What the engines and the manoeuvring thrusters are doing, 0..1, as opposed
  // to what the helm asked for — the two numbers the plume and the sideways
  // puffs are drawn from. Sent because the picture used to be taken from the
  // hull's *speed*, which is a different thing in both directions: a ship
  // coasting at full speed with the throttle closed threw a full flame, and one
  // winding its drive up from rest threw none until it was already moving. The
  // flame is the engine's output; the speed is what the engine has done so far.
  //
  // `drive` is signed: negative is a hull backing down on its retro thrusters.
  // `steer` is the transverse effort, positive to starboard, and it is what
  // turning and sliding both look like from outside.
  HF_SSH_DRIVE,
  HF_SSH_STEER,
};
// int mirror, same index as the float record
enum {
  HF_SSI_SPRITE = 0, // handle into the sprite table
  HF_SSI_FLAGS,      // HF_SHIPF_*
  HF_SSI_TIER,       // hf_tier
  HF_SSI_DESIGN,
  HF_SSI_FACTION,
  HF_SSI_SIZE,       // hf_size_class
  HF_SSI_MATERIAL,
  HF_SSI_MODS_ALIVE,
  HF_SSI_INT_STRIDE,
};
#define HF_SHIP_INT_STRIDE 8

#define HF_SHIPF_PLAYER 0x01
#define HF_SHIPF_BOSS 0x02
#define HF_SHIPF_ELITE 0x04
#define HF_SHIPF_ORGANIC 0x08
#define HF_SHIPF_FIRING 0x10

// shot[i]
enum {
  HF_SP_X = 0,
  HF_SP_Y,
  HF_SP_PX,
  HF_SP_PY,
  HF_SP_VX,
  HF_SP_VY,
  HF_SP_R,
  HF_SP_G,
  HF_SP_B,
  HF_SP_A,
  HF_SP_RADIUS,
  // How much of its flight this round has left, 1 at the muzzle and 0 at the
  // end of its life. A fraction rather than seconds, because the renderers fade
  // a round in and out and only the fraction says how far through it is.
  HF_SP_LIFE,
  HF_SP_KIND,
  // The round's visual roll. Not decoration: three of the styles animate off it
  // — plasma breathes, ion crackles, a mine blinks — and it is what makes them
  // pulse at a fixed rate rather than flickering with the frame rate. The C
  // renderer reads it straight off the projectile; without it here the Godot
  // build can only draw a still round.
  HF_SP_SPIN,
};
#define HF_SHOT_INT_STRIDE 4
enum {
  HF_SPI_FROM_PLAYER = 0,
  HF_SPI_KIND,
  HF_SPI_DAMAGE,
  // What the round looks like in flight (hf_proj_style), which is a different
  // question from what it does.
  //
  // Kind says how the collision layer treats it: a slug, a shell, a missile.
  // Style says what the weapon that fired it declared itself to be, and it is
  // deliberately not a weapon id — the renderer draws seven distinct looks
  // without owning a copy of the weapon table. An ion bolt, a plasma bolt and a
  // point-defence needle are all "a bullet" to the collision code and nothing
  // alike to the eye, and telling them apart is most of what a player reads in
  // a fight.
  HF_SPI_STYLE,
};

// flash[i] — one hardpoint with a muzzle flash on it this frame.
enum {
  HF_SM_X = 0,
  HF_SM_Y,
  HF_SM_AIM,     // radians, the direction the volley went
  HF_SM_SIZE,    // the calibre-derived radius, before the flash's own growth
  HF_SM_R,
  HF_SM_G,
  HF_SM_B,
  HF_SM_T,       // flash strength, 1 at the shot and decaying
  HF_SM_PATTERN, // hf_spread_pattern: the shape the flash takes
  HF_SM_PELLETS, // how many rounds left, which widens a cone
  HF_SM_SPREAD,  // radians, the cone the pellets went down
  HF_SM_FIRED,   // 1 on the barrel that fired, 0 on its idle siblings
};

// fx[i]
enum {
  HF_SF_X = 0,
  HF_SF_Y,
  HF_SF_VX,
  HF_SF_VY,
  HF_SF_R,
  HF_SF_G,
  HF_SF_B,
  HF_SF_A,
  HF_SF_SIZE,
  HF_SF_LIFE, // 1 at birth, 0 at death
  // How long the particle actually lives, in seconds, and how much its radius
  // changes over that life.
  //
  // `life` alone says how far through it is and not how fast, and the two
  // renders cannot both get away with that. A spark lives a fifth of a second
  // and an explosion's smoke two and a half; drawn on the fraction alone, the
  // spark fades over the same stretch as the smoke and the blast loses the
  // snap that makes it read as a blast. `growth` is what turns a puff into a
  // cloud: its radius at age t is size + growth × (1 - life/life_max), worked
  // out in the simulation and sent rather than guessed at from the fraction.
  HF_SF_LIFE_MAX,
  HF_SF_GROWTH,
};
#define HF_FX_INT_STRIDE 1
enum { HF_SFI_KIND = 0 };

// debris[i] — a piece cut out of a hull, carrying that hull's own pixels.
enum {
  HF_SD_X = 0,
  HF_SD_Y,
  HF_SD_ROT,
  HF_SD_SCALE, // world units per sprite pixel
  HF_SD_LIFE,
  HF_SD_LIFE_MAX,
  HF_SD_BURN,
  HF_SD_W,
  HF_SD_H,
};
#define HF_DEBRIS_INT_STRIDE 1

// shock[i] — a blast front. Not decoration: it damages, pushes and sweeps.
enum { HF_SK_X = 0, HF_SK_Y, HF_SK_RADIUS, HF_SK_MAX_RADIUS, HF_SK_LIFE, HF_SK_LIFE_MAX, HF_SK_FLESH, HF_SK_DAMAGE };

// shotfx[i] — a beam traced for one instant, or an arc between two hulls.
enum {
  HF_SX_X0 = 0,
  HF_SX_Y0,
  HF_SX_X1,
  HF_SX_Y1,
  HF_SX_R,
  HF_SX_G,
  HF_SX_B,
  HF_SX_A,
  HF_SX_WIDTH,
  HF_SX_LIFE,
};
#define HF_SHOTFX_INT_STRIDE 1
enum { HF_SXI_KIND = 0 }; // hf_shotfx_kind

// drone[i]
enum { HF_SDR_X = 0, HF_SDR_Y, HF_SDR_ANGLE, HF_SDR_RADIUS, HF_SDR_FIRE_READY, HF_SDR_RESERVED };

// strike[i] — a hangar-launched craft. Player and enemy share the pool; the
// flag in the integer mirror is what tells them apart.
enum {
  HF_ST_X = 0,
  HF_ST_Y,
  HF_ST_VX,
  HF_ST_VY,
  HF_ST_ROT,
  HF_ST_HP,   // fraction of full, so the renderer can dim a damaged craft
  HF_ST_LIFE, // fuel left, 0..1
  HF_ST_CLEAR // 1 while it is still flying straight off the deck
};
enum { HF_STI_FROM_PLAYER = 0, HF_STI_RESERVED };

// loot[i] — salvage on the floor, waiting to be collected.
enum { HF_SL_X = 0, HF_SL_Y, HF_SL_R, HF_SL_G, HF_SL_B };
#define HF_LOOT_INT_STRIDE 2
enum { HF_SLI_KIND = 0, HF_SLI_VALUE };

// ripple[i] — a disturbance travelling across a shield bubble, carried in the
// hull's own frame so the reader rotates it with the ship rather than the
// snapshot baking a rotation that is one tick stale. `age` runs 0 at the
// impact to 1 when it has faded, and `power` is how much the shield absorbed,
// so a heavy round draws a brighter ring than a light one. A record with
// age >= 1 is simply not drawn.
enum { HF_SR_LX = 0, HF_SR_LY, HF_SR_AGE, HF_SR_POWER };

// The most of each thing a single snapshot can carry. A reader allocates for
// these and never has to grow anything mid-frame.
#define HF_SNAP_MAX_SHIPS (HF_ENEMY_MAX + 1)
#define HF_SNAP_MAX_SHOTS HF_PROJ_MAX
#define HF_SNAP_MAX_FX HF_FX_MAX
#define HF_SNAP_MAX_DEBRIS HF_DEBRIS_MAX
#define HF_SNAP_MAX_SHOCKS HF_SHOCK_MAX
#define HF_SNAP_MAX_SHOTFX HF_SHOTFX_MAX
#define HF_SNAP_MAX_DRONES HF_DRONE_MAX
// Strike craft, both sides. A flat record per craft: the renderer needs where
// it is and which way it points, and nothing else about it.
#define HF_SNAP_STRIKE 8
#define HF_SNAP_MAX_STRIKE 32
#define HF_SNAP_STRIKE_INT_STRIDE 2

#define HF_SNAP_MAX_LOOT 512

// Muzzle flashes, computed here rather than reconstructed in the host.
//
// The flash belongs on the hardpoint that actually fired, which means knowing
// which weapon module is which on the player's hull, rotating it into the
// hull's frame, and picking the barrel the volley left from. All of that is
// simulation knowledge. Sending the weapon table and the module geometry over
// so the host could work it out again would be the two-renderer problem in
// miniature: two copies of one rule, drifting.
//
// So the positions are resolved here and the host draws blobs at them. A flash
// lives a fifth of a second and at most a couple are ever up at once, so a
// dozen records is generous for one ship.
//
// It was not generous for a battle. The section used to be built from the
// player's weapons alone, so incoming fire had no flash at all and "tell what
// is being shot at you from the flash" was only deliverable for your own guns.
// Every enemy that shoots now contributes one record, and a busy frame has a
// dozen hulls firing.
#define HF_SNAP_FLASH 12
#define HF_SNAP_MAX_FLASH 40

#define HF_SNAP_FLOAT_CAP                                                                                             \
  (HF_SNAP_HEADER + HF_SNAP_CAMERA + HF_SNAP_STATS + HF_SNAP_MAX_SHIPS * HF_SNAP_SHIP +                                \
   HF_SNAP_MAX_SHOTS * HF_SNAP_SHOT + HF_SNAP_MAX_FX * HF_SNAP_FX + HF_SNAP_MAX_DEBRIS * HF_SNAP_DEBRIS +              \
   HF_SNAP_MAX_SHOCKS * HF_SNAP_SHOCK + HF_SNAP_MAX_SHOTFX * HF_SNAP_SHOTFX + HF_SNAP_MAX_DRONES * HF_SNAP_DRONE +     \
   HF_SNAP_MAX_LOOT * HF_SNAP_LOOT + HF_SNAP_MAX_SHIPS * HF_SNAP_RIPPLE + HF_SNAP_MAX_STRIKE * HF_SNAP_STRIKE +  \
   HF_SNAP_MAX_FLASH * HF_SNAP_FLASH)
#define HF_SNAP_INT_CAP                                                                                               \
  (HF_SNAP_MAX_SHIPS * HF_SHIP_INT_STRIDE + HF_SNAP_MAX_SHOTS * HF_SHOT_INT_STRIDE + HF_SNAP_MAX_FX * HF_FX_INT_STRIDE + \
   HF_SNAP_MAX_DEBRIS * HF_DEBRIS_INT_STRIDE + HF_SNAP_MAX_SHOTFX * HF_SHOTFX_INT_STRIDE +                             \
   HF_SNAP_MAX_LOOT * HF_LOOT_INT_STRIDE + HF_SNAP_MAX_STRIKE * HF_SNAP_STRIKE_INT_STRIDE)

// ── the sprite table ─────────────────────────────────────────────────────────
//
// Godot needs the baked artwork as pixels. Every drawable in the simulation
// owns a slice of that table, addressed by a handle that is stable for as long
// as the thing it belongs to exists, so Godot can keep one texture per handle
// and only re-upload when the version moves.
//
// Handles are allocated by *slot*, not by pointer. A freed SDL texture can be
// reallocated at the same address, so keying textures on pointers would
// eventually show one ship wearing another's artwork — a bug that would appear
// once in a long run and be almost impossible to reproduce. Slotting makes
// reuse explicit: the version changes, and the texture is re-uploaded.
#define HF_SPRITE_NONE 0
#define HF_SPRITE_DESIGN_BASE 1
#define HF_SPRITE_PLAYER_BASE 512
#define HF_SPRITE_ENEMY_BASE 1024
#define HF_SPRITE_DEBRIS_BASE 2048
#define HF_SPRITE_MAX 3072

// The per-module state of one hull, at one texel per grid cell.
//
// This is the data the CPU renderer never had to send and the GPU renderer
// cannot work without. C bakes a hull by *drawing modules*, so when one dies it
// repaints the pixels around it and the knowledge of which cell died stays in
// the draw call. A fragment shader has no cells: it is handed a texture and a
// pixel and has to work out on its own whether that pixel is intact plating or
// the rim of a hole, which it can only do if something tells it where the cells
// are.
//
// So each sprite slot carries its hull's grid — one RGBA texel per cell, where
// R is the module's kind, G its remaining fraction of health, B is 1 for a cell
// that has taken any damage at all, and A is 1 for a living module. A hull that
// was never hit still has a mask, and it is cheaper to send it once than to make
// the shader guess.
//
// `stamp` is what makes this affordable: a checksum over every module's health,
// which changes exactly when the mask does. A battle with sixty hulls in it
// rebuilds two or three masks a frame and not sixty.
#define HF_MASK_MAX (HF_GRID_MAX * HF_GRID_MAX)

// The pool is bounded because the sprite table is not: there are three thousand
// sprite handles and at most a couple of hundred live hulls, and a mask inside
// every slot cost nine megabytes of the bridge — which is a struct that gets
// allocated on the stack in a few places, so the cost of putting it there was a
// segfault in a harness that had been fine the day before.
#define HF_MASK_SLOTS 256

typedef struct {
  int gw, gh;      // grid dimensions, one texel each
  int margin;      // HF_SPRITE_MARGIN, so the shader can map pixels to cells
  int px_per_cell; // HF_PX_PER_CELL, likewise
  uint32_t stamp;  // health checksum the mask was built from
  int16_t owner;   // sprite handle this was built for, or 0
  // Whether anything on this hull has been hit at all. A hull at full health —
  // and most of the field is, most of the time — needs two texture samples to
  // draw; a wounded one needs seven. Reported through the sign of
  // `px_per_cell`, which is a constant of the art and cannot be negative.
  bool hit;
  // Which frame last asked for it, so the pool can hand a stale slot to a new
  // hull instead of running out. Not a clock: the bridge's own frame counter.
  uint64_t used_frame;
  bool ready;
  uint8_t rgba[HF_MASK_MAX * 4];
} hf_damage_mask;

typedef struct {
  bool used;
  const hf_sprite *spr; // identity, for change detection only
  int w, h;
  // The relief this handle's hull was baked with, or NULL. It never changes
  // once baked — a hull that has been shot to pieces keeps its construction —
  // so it is uploaded once per handle and the version counter ignores it.
  const hf_sprite *nrm;
  // What its owner knows about its own artwork. For a ship this is the number
  // of living modules: the one thing that changes exactly when the pixels do.
  int hint;
  uint64_t version; // bumps whenever the pixels change

  // Which mask in the pool, if any, describes this handle's hull. An index
  // rather than the mask itself: see HF_MASK_SLOTS.
  int16_t mask;
} hf_sprite_slot;

typedef struct {
  // The simulation, running exactly as the standalone binary runs it.
  hf_gfx gfx;
  hf_battle battle;
  bool running;

  // A sprite table is rebuilt every frame from whatever is alive; entries are
  // then diffed against the previous frame to decide what to re-upload.
  hf_sprite_slot slots[HF_SPRITE_MAX];
  bool slot_dirty[HF_SPRITE_MAX]; // pixels changed since the last upload
  // The module grids, one per hull that has one. Handed out on demand and never
  // freed: a handle is a slot that gets recycled, and a mask that was dropped
  // when its ship died would have to be rebuilt from scratch on the next frame
  // for a hull that is still there.
  hf_damage_mask masks[HF_MASK_SLOTS];
  uint64_t frame;

  // The saved record, loaded on first use and written back when it changes.
  hf_meta meta;
  bool meta_loaded;

  // Reused across frames so a snapshot allocates nothing.
  float *f32;
  int32_t *i32;
  int f32_n, i32_n;
} hf_bridge;

bool hf_bridge_start(hf_bridge *br, uint64_t seed, const char *bot, int width, int height);
// Starts a run with the player's saved progress applied. Kept separate from the
// plain start so a screenshot run is still a fair measurement.
bool hf_bridge_start_ex(hf_bridge *br, uint64_t seed, const char *bot, int width, int height, bool use_meta);
void hf_bridge_stop(hf_bridge *br);
void hf_bridge_step(hf_bridge *br, float dt);
// Development only: replaces everything in flight with one round of every
// weapon look the table can produce, and returns how many were placed.
int hf_bridge_stage_weapon_styles(hf_bridge *br);

// One explosion, placed and aged to a chosen moment, for a screenshot. Mirrors
// the C renderer's --blast so both builds can take the same frame.
int hf_bridge_stage_blast(hf_bridge *br, float radius, int strength, float age);

// The name and the cause of one sound, written into `out`. Returns the length,
// or 0 for an id that does not exist.
int hf_bridge_sound_name(int id, char *out, int cap);
int hf_bridge_sound_cause(int id, char *out, int cap);
void hf_bridge_stop(hf_bridge *br);
void hf_bridge_step(hf_bridge *br, float dt);

// Fills the caller's arrays and returns the number of floats actually written.
// `f32_cap` and `i32_cap` are element counts, not bytes.
int hf_bridge_snapshot(hf_bridge *br, float *f32, int f32_cap, int32_t *i32, int i32_cap);

// Sprite access. `meta` receives {w, h, version_lo, version_hi} and the return
// value is false when the handle is not live this frame.
bool hf_bridge_sprite_meta(hf_bridge *br, int handle, int32_t meta[4]);
// Copies the sprite's pixels out as RGBA8, top-left origin, `out` sized
// w*h*4 from a previous sprite_meta call.
bool hf_bridge_sprite_pixels(hf_bridge *br, int handle, uint8_t *out);

// The same handle's baked normal map, or false when the hull has none — which
// is a hull the renderer lights the old way rather than a failure.
//
// Reached through the handle rather than through the design because that is how
// the renderer has it: it is holding a handle the snapshot gave it and nothing
// else. `hf_bridge_design_normal` is the same thing asked by design index, for
// the tests, which is the only caller that has one.
bool hf_bridge_sprite_normal(hf_bridge *br, int handle, uint8_t *out);
bool hf_bridge_design_normal(hf_bridge *br, int design_idx, int32_t meta[4], uint8_t *out);

// Reads a design's pristine artwork directly, for the hangar and for previews
// where no ship instance exists yet.
bool hf_bridge_design_sprite(hf_bridge *br, int design_idx, int32_t meta[4], uint8_t *out);

// The module grid behind a handle's artwork, for a renderer that has to decide
// per pixel what the hull is made of.
//
// `meta` receives {gw, gh, margin, px_per_cell} and `out` the grid as RGBA8,
// gw × gh texels, 4 bytes each — R kind, G health left, B damaged, A alive.
// Returns false for a handle with no grid, which is every handle that is not a
// ship's hull: the caller draws those as it did before.
//
// There is no version here on purpose. The mask is keyed to the sprite's own
// version, which the caller already tracks, so a second counter could only
// disagree with the first.
bool hf_bridge_sprite_mask(hf_bridge *br, int handle, int32_t meta[4], uint8_t *out);

// ── between runs ─────────────────────────────────────────────────────────────
//
// The hangar is the screen that spends what the last run earned. Everything it
// needs already exists in meta.h; what it needs from here is a flat description
// and a way to act on it.
//
// The record is loaded once when the bridge starts and written back when
// something is bought, rather than being read and written per frame. A file
// write per frame would be a file write per frame.

// ints out: { scrap_lo, scrap_hi, runs, wins, best_kills, best_time_s,
//             selected_ship, n_tracks, n_ships, hull, shield, damage, speed,
//             salvage, headstart, module_mul_milli, shield_mul_milli,
//             damage_mul_milli, speed_mul_milli, xp_mul_milli }
#define HF_UI_META_HEADER 20
int hf_bridge_meta_state(hf_bridge *br, int32_t *out, int cap);

// Per track: { level, max_level, cost, per_level_milli, affordable }
#define HF_UI_TRACK_STRIDE 5
int hf_bridge_meta_track(hf_bridge *br, int index, int32_t *out, int cap);
int hf_bridge_meta_track_name(int index, char *out, int cap);
int hf_bridge_meta_track_desc(int index, char *out, int cap);

// What the player's guns are doing, one record per mount, for the overlay that
// draws their arcs and their dispersion on the screen.
//
// Everything is in milliradians and in the hull's own frame, because the client
// draws it and the client has no business knowing how a mount is stored: it
// needs where a gun *can* shoot, where it *is* pointing, and how wide its
// pattern is. `masked` is carried as a flag rather than left to be inferred from
// silence, because "this gun cannot shoot because the turret is across it" is a
// different thing from "this gun is reloading" and the player is owed the
// difference.
//
// { id, hardpoint, side, masked, level, bearing_mrad, arc_mrad, aim_mrad, spread_mrad }
#define HF_UI_GUN_STRIDE 9
// Room for a mount per hardpoint, which is the most a hull can declare. It has
// to be the most: the caller passes this as the cap, the bridge fills records
// until the cap is reached, and a cap that is one mount short drops the *last*
// mount — which on a hull whose guns are listed after its engines is every gun
// it has, silently, with an overlay that still draws the hull perfectly well.
#define HF_UI_GUN_CAP (HF_HARDPOINT_MAX * HF_UI_GUN_STRIDE)
_Static_assert(HF_UI_GUN_CAP / HF_UI_GUN_STRIDE >= HF_HARDPOINT_MAX, "room for every mount");
int hf_bridge_player_guns(hf_bridge *br, int32_t *out, int cap);

// What the hull is wearing, one record per engine, manoeuvring thruster and gun:
// where it is in the hull's own frame, how big it is, what it is doing.
//
// These exist because the renderer had none of it. A plume was hung off the
// stern of the *sprite* and a manoeuvring puff off its outline, which on a hull
// whose nozzles sit two thirds of the way across the transom puts the flame out
// of the ship's middle and the thrusters in empty space behind it — the player's
// report, and the reason the drawing's own mount coordinates are now carried all
// the way to the screen.
//
// { kind, aim_mrad, recoil_milli, flash_milli, wx_milli, wy_milli, r_milli,
//   art_handle, pivot_x_px, pivot_y_px, art_mrad }
//
// Positions are world units ×1000 in the hull's frame, nose towards -Y. For a
// *gun* the last four carry the art that turns with it: the sprite handle of the
// patch cut out of the hull's drawing, the point inside that patch the mount
// turns about, and the angle to turn it by. The angle is measured from the way
// the mount was drawn — a mount's art is painted laid on its own declared
// bearing, so a turret's faces the nose and a stern nest's faces aft-outward,
// and what the client applies is the difference. Barrel length, which is where
// the flash goes, is not a field: it is how far the muzzle is above the pivot in
// the patch's own pixels, and the patch is on the client's side already.
//
// `art_handle` is zero for a hull whose mounts were not cut out of the drawing,
// which is every hull drawn before this existed, and for a mount that has been
// shot off — the handle is the thing that disappears from the ship when the
// module under the mount dies.
#define HF_UI_FIX_STRIDE 11
// And the same buffer arithmetic as the mounts above, in records: a hull's
// engines and thrusters come first and its guns after them, so a cap that is one
// record short is a cap that silently removes the guns from the picture while
// leaving the plumes exactly where they were — which is the bug this line
// exists to make impossible.
#define HF_UI_FIX_CAP ((HF_FIXTURE_MAX + HF_HARDPOINT_MAX) * HF_UI_FIX_STRIDE)
_Static_assert(HF_UI_FIX_CAP / HF_UI_FIX_STRIDE >= HF_FIXTURE_MAX + HF_HARDPOINT_MAX,
               "room for every engine, thruster and gun");
int hf_bridge_player_fixtures(hf_bridge *br, int32_t *out, int cap);

// Per ship: { unlocked, cost, selected, faction, size, n_start_weapons }
#define HF_UI_SHIP_STRIDE 6
int hf_bridge_meta_ship(hf_bridge *br, int index, int32_t *out, int cap);
int hf_bridge_meta_ship_name(int index, char *out, int cap);
int hf_bridge_meta_ship_desc(int index, char *out, int cap);

// Returns 1 when something was bought. Both write the record back, so a hangar
// visit that spends scrap survives being closed.
int hf_bridge_meta_buy_track(hf_bridge *br, int index);
int hf_bridge_meta_buy_ship(hf_bridge *br, int index);
void hf_bridge_meta_select_ship(hf_bridge *br, int index);
void hf_bridge_meta_save(hf_bridge *br);

// Banks the run that just ended and writes the record back.
//
// Nothing in the Godot front end called hf_battle_bank_run, so every run played
// through it paid nothing: `runs`, `wins`, `scrap`, `best_kills` and
// `best_time_s` never moved, the hangar could never afford its first track, and
// no progress file was ever written. The summary screen showed the run's kill
// count where the salvage line should have been, which is what made it look as
// though the run had been paid for.
//
// Returns the salvage this run earned, or 0 when there is nothing to bank or it
// has been banked already: hf_battle_bank_run is idempotent, so asking on every
// frame of the summary screen pays exactly once.
int hf_bridge_bank_run(hf_bridge *br);

// Ends a run the player walked away from -- the window was closed mid-fight, or
// they chose QUIT from the menu rather than flying into the summary -- and banks
// what it earned, on the same path a death takes.
//
// Without it, leaving was the only losing move: a run that is still in progress
// has no outcome, hf_bridge_bank_run refuses it, and everything the run had
// earned died with the window. Returns the salvage paid, or 0 if there was no
// run to end.
int hf_bridge_abandon_run(hf_bridge *br);

// The hull a run should start with, so the hangar's choice reaches the battle.
int hf_bridge_meta_selected_ship(hf_bridge *br);

// ── sound ────────────────────────────────────────────────────────────────────
//
// The mixer is used for its design, not its output: Godot renders each sound
// once through it and then plays them itself. That keeps every weapon's voice
// and the recorded samples exactly as they were in the standalone build, while
// the window gets one audio engine rather than two.

#define HF_SND_MAX_FRAMES (HF_SND_RATE * 3) // three seconds is longer than any sound here

int hf_bridge_sound_count(void);
// Renders sound `id` into interleaved stereo floats. Returns the number of
// frames written, which is 0 for an unknown id.
int hf_bridge_sound_render(hf_bridge *br, int id, float *out, int frames);
// Takes the events since the last call, as five floats each:
// { id, x, y, gain, positional }. Returns the number of *events*.
#define HF_SND_EVENT_STRIDE 5
#define HF_SND_EVENT_CAP (HF_SND_CAPTURE_MAX * HF_SND_EVENT_STRIDE)
int hf_bridge_sound_events(hf_bridge *br, float *out, int cap);

// ── the modal screens ────────────────────────────────────────────────────────
//
// A card choice and a chest reveal both stop the world. They are not part of
// the per-frame snapshot because they are only on screen for a moment and are
// small: the interface asks for them while they are up, and for nothing the
// rest of the time.
//
// Until something asks for them, the run resolves both itself from its own
// seeded stream — which is what keeps a headless run reproducible. A live
// window calls hf_bridge_set_interactive(true) and the run then waits for a
// choice instead, so the same code serves both.

// ints out: { choosing, n_cards, level, pending_levels, hp_or_0 }
#define HF_UI_CARD_CAP (HF_UI_CARD_HEADER + HF_UI_CARD_MAX * HF_UI_CARD_STRIDE)
#define HF_UI_CARD_HEADER 5
// Per card: { kind, id, level, slot, rgb_r, rgb_g, rgb_b, rarity, max_level }
#define HF_UI_CARD_STRIDE 9
#define HF_UI_CARD_MAX HF_CARD_CHOICES

int hf_bridge_card_state(hf_bridge *br, int32_t *out, int cap);
void hf_bridge_card_choose(hf_bridge *br, int index);
// Copies the card's display name into `out`, NUL-terminated. Returns the length
// or -1 if there is no such card.
int hf_bridge_card_name(hf_bridge *br, int index, char *out, int cap);
int hf_bridge_card_desc(hf_bridge *br, int index, char *out, int cap);

// floats out: { open_t, open_flash }
#define HF_UI_CHEST_FHEADER 2
// ints out: { opening, done, choosing, slot, n_items, evolved, evolved_from,
//             evolved_to, evolved_slot, n_chests }
#define HF_UI_CHEST_IHEADER 10
#define HF_UI_CHEST_ICAP (HF_UI_CHEST_IHEADER + HF_UI_CHEST_MAX_ITEMS * HF_UI_CHEST_STRIDE)
#define HF_UI_CHEST_FCAP HF_UI_CHEST_FHEADER

// Per item: the same stride as a card, minus slot.
#define HF_UI_CHEST_STRIDE 9
#define HF_UI_CHEST_MAX_ITEMS HF_CHEST_MAX_ITEMS

int hf_bridge_chest_state(hf_bridge *br, float *fo, int fcap, int32_t *io, int icap);
int hf_bridge_chest_item_name(hf_bridge *br, int index, char *out, int cap);
void hf_bridge_chest_confirm(hf_bridge *br, int choice);

// ── the mount picker ─────────────────────────────────────────────────────────
//
// A weapon does not go where the game decides: it goes where the player puts it,
// and this is the state of that decision. It is up when a weapon is waiting —
// from a chest item or from a level-up card, which are the same screen here on
// purpose — and the world is stopped while it is.
//
// The fit is reported whole rather than one slot at a time: choosing a mount is
// a comparison, and a screen that cannot see the other five cannot help make it.

// ints out: { laying_out, pending_id, pending_kind, n_weapons, n_mounts,
//             pending_rgb_r, pending_rgb_g, pending_rgb_b, pending_rarity }
//
// The pending weapon's own colour is in the header rather than looked up from
// the fit, because the weapon being installed is usually one the player does not
// own yet: it has no mount to read a colour off.
//
// `pending_kind` is the card kind of what is waiting — HF_CARD_WEAPON_NEW for a
// weapon, HF_CARD_WEAPON_MOD for an elemental mod — because the same screen asks
// both questions and the words on it are not the same.
#define HF_UI_FIT_HEADER 9
// Per mount: { id, kind, level, mount, rgb_r, rgb_g, rgb_b, rarity, mods }. An
// empty mount has id == -1 and nothing else filled in. `mods` is the gun's mod
// levels packed two bits each (HF_WMOD_PACK over all five), so the screen can
// say which of the guns already carry the mod that is being fitted.
#define HF_UI_FIT_STRIDE 9
#define HF_UI_FIT_CAP (HF_UI_FIT_HEADER + HF_WEAPON_SLOTS * HF_UI_FIT_STRIDE)

int hf_bridge_fit_state(hf_bridge *br, int32_t *out, int cap);
// Installs the waiting weapon in `slot`. Ignored when nothing is waiting.
void hf_bridge_fit_place(hf_bridge *br, int slot);
// Refuses whatever screen is up: the waiting weapon, the offered card, or a
// chest reveal that has finished. The one answer that takes nothing.
void hf_bridge_decline(hf_bridge *br);
// The display name and the one-line designation of any weapon in the table, by
// id, with no run involved: the picker names mounts the player may not own.
int hf_bridge_weapon_name(int id, char *out, int cap);
int hf_bridge_weapon_desc(int id, char *out, int cap);
// The elemental mod the picker is asking about, when what is waiting is a mod
// rather than a weapon (fit_state's `pending_kind` says which).
int hf_bridge_mod_name(int id, char *out, int cap);
int hf_bridge_mod_desc(int id, char *out, int cap);

// The player's gun mounts, in the hull's own frame and in the snapshot's world
// units, so a screen can draw them on the hull the player is flying rather than
// on a diagram of one. Floats out: { x, y } pairs. Returns how many were
// written. These are the hull's WEAPON modules — where the guns physically are
// — not the fit's slots, which are a list of what is installed.
//
// The cap is generous on purpose: a capital's hull carries more gun mounts than
// the player has slots, and a cap that fitted the fit would silently hide the
// mounts of the biggest hull in the game.
#define HF_MOUNT_CAP 32 // { x, y } pairs
int hf_bridge_player_mounts(hf_bridge *br, float *out, int cap);

// Development only: puts a weapon in the player's hands and leaves the picker
// up, so the screen can be photographed without waiting for a chest to drop a
// weapon at a moment when a screenshot is being taken. Uses the real offer path
// — the same `offer_weapon` a card uses — so what is photographed is what the
// game shows.
bool hf_bridge_debug_fit(hf_bridge *br, int weapon_id);

// Development only: shoots the bridge off the nearest live enemy with the
// damage path the game itself uses, so the destruction — the fuse, the shedding,
// the break-up — runs for real instead of being staged. A person testing the
// damage model should not have to grind a capital down to see it come apart.
bool hf_bridge_debug_break(hf_bridge *br);

// Development and verification only: wears the nearest enemy down to `frac` of
// its modules and stops there, so a hull with holes in it can be looked at while
// it is still a hull.
//
// This exists because the damage model has no such state. A module in this game
// is not worn down, it is killed — measured, six light rounds leave modules at
// zero health and the mask's health field is 255 or 0 on every hull the game
// produces — and a hull that has lost modules is replaced by the wave system on
// the tick it dies. So a wounded hull cannot be waited for; it has to be made.
//
// Returns false when there is no enemy to wound.
bool hf_bridge_debug_wound(hf_bridge *br, float frac);

// Turns the run's own card and chest resolution off, so a window can answer
// them. Idempotent.
void hf_bridge_set_interactive(hf_bridge *br, bool on);

// Whether the run is waiting for a person. Read back rather than assumed: the
// flag is set once per run and there are two ways a run can start, and the one
// that missed it answered its own level-up cards for the player — the screen
// still appeared, the simulation resolved it a frame later, and what was left
// on the glass was a card screen that answered nothing.
bool hf_bridge_interactive(hf_bridge *br);

// ── posing a shield, for screenshots ─────────────────────────────────────────
//
// The four bubble states are transient properties of a live fight, and waiting
// for each one to happen is not evidence: a ripple lives four tenths of a
// second, a break less than one, and the shield spends almost the whole run at
// full charge because it regenerates faster than anything shoots it down. It
// also cannot be waited for safely — a card or a chest screen can open over the
// moment it finally does, which is exactly what a `--hold` loop captures.
//
// So the fields the damage code sets are set directly instead: charge, state,
// break timer, hit bloom and a list of ripples with chosen ages. Nothing about
// the drawing changes — the same `_draw_shield` runs — so a frame produced this
// way is a frame the game could have shown, with the world around it untouched.
//
// `pose` layout: { frac, state, break_level, hit, n_ripples, then n × {lx, ly,
// age, power} }. Applies to the player's hull, which is the only one in the
// game with an emitter. Returns false when there is no live player to pose.
bool hf_bridge_debug_shield(hf_bridge *br, const float *pose, int n);

const char *hf_bridge_last_error(void);

#endif // HF_BRIDGE_H
