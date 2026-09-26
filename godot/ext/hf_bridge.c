// hf_bridge.c — see hf_bridge.h.
//
// The simulation runs here, unchanged and windowless, and this file's only job
// is to describe the resulting scene as numbers.
#include "hf_bridge.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "engine/snd.h"

static char g_error[512];

// Defined with the rest of the hangar plumbing at the bottom; the run start
// needs it to decide whether to hand the simulation a saved record.
static hf_meta *meta_of(hf_bridge *br);
static char g_error[512];

const char *hf_bridge_last_error(void) { return g_error; }

// Extracts one channel from a packed pixel. SDL3 dropped the per-channel loss
// fields, so the scaling is done here; every format this reads back has 8-bit
// channels, but the general case costs nothing and cannot silently truncate a
// 5-bit channel into something that looks like a shading bug.
static uint8_t channel(uint32_t p, uint32_t mask, uint8_t shift, uint8_t bits) {
  if (!mask || bits == 0) return 255;
  const uint32_t v = (p & mask) >> shift;
  if (bits == 8) return (uint8_t)v;
  return (uint8_t)((v * 255u) / ((1u << bits) - 1u));
}

static void set_error(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_error, sizeof g_error, fmt, ap);
  va_end(ap);
}

// ── sprite table ─────────────────────────────────────────────────────────────

// Claims a handle for `spr` and bumps its version when the pixels behind it
// change. `hint` is whatever the owner knows about its own artwork — for a
// ship that is the count of living modules, which is exactly the thing that
// changes when a hull is holed. Using it rather than hashing pixels keeps the
// per-frame cost at zero and the detection exact.
// A checksum over every module's health: the one number that changes exactly
// when a hull's damage mask does.
//
// `hint` — the count of living modules — is not enough on its own. A module can
// be worn down without dying, and a mask that only moved when something died
// would show a hull at full health with half its plating chewed off. The sum
// moves on every wound and never moves otherwise.
// The health lives on the *instance*, not on the design.
//
// This is the bug that cost a whole evening, and it explains four dumps that all
// came back with every module at full health. `hf_ship_damage` writes into
// `s->hp[i]`; the design's `mods[i].hp` is the *starting* health and never moves.
// A mask built from the design therefore describes a pristine ship for the whole
// of a fight, and would draw a hull with holes as untouched — which is worse than
// having no mask at all, because the shader would believe it.
static uint32_t ship_health_stamp(const hf_ship *s) {
  uint32_t sum = 2166136261u;
  for (int i = 0; i < s->design->n_mods; i++) {
    sum ^= (uint32_t)s->hp[i];
    sum *= 16777619u;
  }
  return sum ? sum : 1u;
}

// Rebuilds a slot's damage mask from the design behind its current pixels.
//
// One texel per grid cell, not per pixel: a hull is at most 28 by 28 cells, so
// the whole grid is 3 KB, and a shader can find a pixel's cell by arithmetic
// because the cell size is a constant of the art.
static hf_damage_mask *mask_for(hf_bridge *br, int handle, bool create, const hf_ship_design *d,
                                uint32_t stamp) {
  hf_sprite_slot *s = &br->slots[handle];
  if (s->mask > 0 && s->mask < HF_MASK_SLOTS) {
    hf_damage_mask *m = &br->masks[s->mask];
    if (m->owner == (int16_t)handle) {
      m->used_frame = br->frame;
      return m;
    }
  }
  if (!create) return NULL;
  // A free slot, or the oldest one: a hull that has been in the fight longest
  // loses its mask before a hull that has just arrived does. Rebuilding one is
  // a pass over at most 256 modules.
  int pick = -1;
  for (int i = 1; i < HF_MASK_SLOTS; i++) {
    if (!br->masks[i].ready) {
      pick = i;
      break;
    }
  }
  if (pick < 0) {
    uint64_t oldest = 0;
    for (int i = 1; i < HF_MASK_SLOTS; i++) {
      const uint64_t used = br->masks[i].used_frame;
      if (pick < 0 || used < oldest) {
        oldest = used;
        pick = i;
      }
    }
  }
  hf_damage_mask *m = &br->masks[pick];
  m->owner = (int16_t)handle;
  m->used_frame = br->frame;
  m->stamp = 0;
  s->mask = (int16_t)pick;
  (void)d;
  (void)stamp;
  return m;
}

static void mask_rebuild(hf_damage_mask *m, const hf_ship *s, uint32_t stamp) {
  const hf_ship_design *d = s->design;
  const int gw = d->gw > HF_GRID_MAX ? HF_GRID_MAX : d->gw;
  const int gh = d->gh > HF_GRID_MAX ? HF_GRID_MAX : d->gh;
  m->gw = gw;
  m->gh = gh;
  m->margin = HF_SPRITE_MARGIN;
  // How far apart the cells are *in this hull's own artwork*, which is a
  // property of the drawing and not of the constant. A generated hull is baked
  // at HF_PX_PER_CELL, so for one of those the two are the same number; a drawn
  // hull is baked at whatever density its drawing was cut at, which is
  // `world_per_px` turned around. Sending the constant for both put the damage
  // mask of any hull drawn at another density on the wrong cells — invisible
  // while every drawing happened to be cut at sixteen, and wrong the moment one
  // was not.
  const float ppc = (d->world_per_px > 0.0f) ? 1.0f / d->world_per_px : (float)HF_PX_PER_CELL;
  m->px_per_cell = (int)(ppc + 0.5f);
  m->stamp = stamp;
  m->hit = false;
  memset(m->rgba, 0, sizeof m->rgba);
  for (int i = 0; i < d->n_mods; i++) {
    const hf_module *mod = &d->mods[i];
    const int gx = (int)mod->gx;
    const int gy = (int)mod->gy;
    if (gx < 0 || gy < 0 || gx >= gw || gy >= gh) continue;
    const int hp = (int)s->hp[i];
    const float frac = mod->hp_max > 0 ? (float)hp / (float)mod->hp_max : 0.0f;
    const float hurt = frac >= 1.0f ? 0.0f : 1.0f;
    uint8_t *t = &m->rgba[(gy * gw + gx) * 4];
    t[0] = mod->kind;
    t[1] = (uint8_t)((frac <= 0.0f ? 0.0f : (frac >= 1.0f ? 1.0f : frac)) * 255.0f + 0.5f);
    t[2] = (uint8_t)(hurt * 255.0f + 0.5f);
    t[3] = s->alive[i] ? 255 : 0;
    if (hurt > 0.0f) m->hit = true;
  }
  m->ready = true;
}

static void sprite_claim(hf_bridge *br, int handle, const hf_sprite *spr, const hf_sprite *nrm, int hint,
                         const hf_ship *ship, uint32_t stamp) {
  if (handle <= HF_SPRITE_NONE || handle >= HF_SPRITE_MAX || !spr) return;
  hf_sprite_slot *s = &br->slots[handle];
  const bool same = s->used && s->spr == spr && s->hint == hint;

  // The mask is rebuilt even on the frames the artwork does not move: the
  // artwork is repainted when a module dies, and the mask has to follow a module
  // that is merely being worn down.
  // Only a hull that is wearing its own damaged artwork gets a grid. The design's
  // shared handle cannot have one: it is the same texture for every ship of that
  // design, and they are not all in the same state of repair.
  if (ship && spr != ship->design->sprite) {
    hf_damage_mask *m = mask_for(br, handle, true, ship->design, stamp);
    if (m && (m->stamp != stamp || m->gw != ship->design->gw)) {
      mask_rebuild(m, ship, stamp);
      m->used_frame = br->frame;
      // The host keys its texture on the sprite's version, so a mask that
      // changed on its own has to move it or the new grid never reaches the GPU.
      s->version++;
      br->slot_dirty[handle] = true;
    }
  } else {
    s->mask = 0;
  }

  if (same) return;

  const bool new_identity = !s->used || s->spr != spr;
  s->used = true;
  s->spr = spr;
  s->nrm = nrm;
  s->hint = hint;
  s->version++;
  if (new_identity) {
    s->w = spr->w;
    s->h = spr->h;
  }
  br->slot_dirty[handle] = true;
}

static void sprites_begin_frame(hf_bridge *br) {
  for (int i = 0; i < HF_SPRITE_MAX; i++) br->slots[i].used = false;
}

// Reads a baked sprite back out of the software renderer as RGBA8.
//
// A hull's artwork only exists as an SDL texture, because that is what the
// baking draws into, so getting the pixels out means pointing the renderer at
// it and asking. This happens on damage, not per frame.
// A sprite that was made from a surface already has its pixels, and they are
// read from there.
//
// Reading them back off the texture instead is what the drawn hulls were doing,
// and a texture created by SDL_CreateTextureFromSurface is not a render target
// the way a baked hull's is: what comes back is noise. Every enemy in the first
// level shimmered, and the player's own ship — baked, and read the old way —
// was fine, which is exactly the shape of a bug that only shows up on the new
// path.
static bool surface_read_rgba(const hf_sprite *spr, uint8_t *out) {
  const SDL_Surface *surf = spr->src;
  const SDL_PixelFormatDetails *f = SDL_GetPixelFormatDetails(surf->format);
  if (!f || f->bytes_per_pixel != 4) return false;
  for (int y = 0; y < spr->h; y++) {
    const uint8_t *src = (const uint8_t *)surf->pixels + (size_t)y * surf->pitch;
    uint8_t *dst = out + (size_t)y * spr->w * 4;
    for (int x = 0; x < spr->w; x++) {
      const uint32_t p = ((const uint32_t *)src)[x];
      dst[x * 4 + 0] = channel(p, f->Rmask, f->Rshift, f->Rbits);
      dst[x * 4 + 1] = channel(p, f->Gmask, f->Gshift, f->Gbits);
      dst[x * 4 + 2] = channel(p, f->Bmask, f->Bshift, f->Bbits);
      dst[x * 4 + 3] = channel(p, f->Amask, f->Ashift, f->Abits);
    }
  }
  return true;
}

static bool sprite_read_rgba(hf_bridge *br, const hf_sprite *spr, uint8_t *out) {
  if (spr->src) return surface_read_rgba(spr, out);
  SDL_Renderer *ren = br->gfx.ren;
  SDL_Texture *prev = SDL_GetRenderTarget(ren);
  // Cleared first, because SDL keeps the last error around until something
  // overwrites it: a read that failed for one reason reported whatever the
  // previous failure had been, and the message sent the reader after the wrong
  // thing entirely.
  SDL_ClearError();
  if (!SDL_SetRenderTarget(ren, spr->tex)) {
    set_error("cannot target sprite %dx%d: %s", spr->w, spr->h, SDL_GetError());
    return false;
  }
  SDL_ClearError();
  SDL_Surface *surf = SDL_RenderReadPixels(ren, NULL);
  SDL_SetRenderTarget(ren, prev);
  if (!surf) {
    set_error("sprite readback %dx%d failed: %s", spr->w, spr->h, SDL_GetError());
    return false;
  }

  // Swizzled by hand rather than through SDL_ConvertSurface: a converting blit
  // is free to premultiply, and a ship sprite that arrives in Godot with its
  // colour multiplied into its alpha looks burnt rather than damaged.
  const SDL_PixelFormatDetails *f = SDL_GetPixelFormatDetails(surf->format);
  if (!f || f->bytes_per_pixel != 4) {
    set_error("unexpected sprite pixel format %u", (unsigned)surf->format);
    SDL_DestroySurface(surf);
    return false;
  }
  for (int y = 0; y < spr->h; y++) {
    const uint8_t *src = (const uint8_t *)surf->pixels + (size_t)y * surf->pitch;
    uint8_t *dst = out + (size_t)y * spr->w * 4;
    for (int x = 0; x < spr->w; x++) {
      const uint32_t p = ((const uint32_t *)src)[x];
      dst[x * 4 + 0] = channel(p, f->Rmask, f->Rshift, f->Rbits);
      dst[x * 4 + 1] = channel(p, f->Gmask, f->Gshift, f->Gbits);
      dst[x * 4 + 2] = channel(p, f->Bmask, f->Bshift, f->Bbits);
      dst[x * 4 + 3] = channel(p, f->Amask, f->Ashift, f->Abits);
    }
  }
  SDL_DestroySurface(surf);
  return true;
}

// ── lifecycle ────────────────────────────────────────────────────────────────

bool hf_bridge_start(hf_bridge *br, uint64_t seed, const char *bot, int width, int height) {
  return hf_bridge_start_ex(br, seed, bot, width, height, false);
}

// `use_meta` is what separates a game from a measurement.
//
// Every balance number this project has was measured with no permanent
// upgrades, deliberately, so that a measurement is about the game rather than
// about how long the machine has been playing. A screenshot run therefore
// starts clean even if the player has bought every track. The hangar is the
// other case: it exists precisely so that what was bought changes the next run.
bool hf_bridge_start_ex(hf_bridge *br, uint64_t seed, const char *bot, int width, int height, bool use_meta) {
  memset(br, 0, sizeof *br);
  g_error[0] = '\0';

  // A windowless software renderer. The dummy video driver means no window and
  // no presentation, but the renderer is real and can be targeted, which is
  // what the hull baking needs.
  if (!hf_gfx_init(&br->gfx, "hulkfall-godot", width, height, true)) {
    set_error("headless renderer failed");
    return false;
  }

  // Sound belongs to Godot now, so the mixer runs for its design rather than
  // its output: no device is opened, and the events it would have played are
  // captured for the host to play instead.
  hf_snd_init_offline();
  hf_snd_capture(true);

  const hf_meta *meta = use_meta ? meta_of(br) : NULL;
  if (!hf_battle_init(&br->battle, br->gfx.ren, seed, bot, meta)) {
    set_error("battle failed to start");
    hf_gfx_free(&br->gfx);
    return false;
  }
  // Headless means headless: no cards to click and no progress file to touch.
  br->battle.interactive = false;
  br->battle.persist_meta = false;
  br->running = true;
  return true;
}

void hf_bridge_stop(hf_bridge *br) {
  if (!br->running) return;
  hf_battle_free(&br->battle, br->gfx.ren);
  hf_gfx_free(&br->gfx);
  br->running = false;
}

void hf_bridge_step(hf_bridge *br, float dt) {
  if (!br->running) return;
  hf_battle_tick(&br->battle, br->gfx.ren, dt);
  br->frame++;
}

// Replaces everything in flight with one round of every weapon look the table
// can produce. Development only: it exists so a frame can be taken that shows
// all nine shapes at once, which no battle ever does.
//
// It goes through the simulation rather than being drawn by the caller for the
// same reason the snapshot exists at all: two renderers comparing their output
// have to be looking at the same thing, and the only way to guarantee that is
// for one side to place it and the other to read it.
// The name and the cause of one sound, for the screen that plays them one at a
// time. Copied into the caller's buffer rather than returned as a pointer: the
// caller is a GDExtension method that has to hand back a Godot String, and a
// pointer into a static table is not something to be casual about across an ABI.
int hf_bridge_sound_name(int id, char *out, int cap) {
  if (!out || cap <= 0) return 0;
  if (id < 0 || id >= HF_SND_COUNT) {
    out[0] = '\0';
    return 0;
  }
  snprintf(out, (size_t)cap, "%s", hf_snd_name((hf_snd_id)id));
  return (int)strlen(out);
}

int hf_bridge_sound_cause(int id, char *out, int cap) {
  if (!out || cap <= 0) return 0;
  if (id < 0 || id >= HF_SND_COUNT) {
    out[0] = '\0';
    return 0;
  }
  snprintf(out, (size_t)cap, "%s", hf_snd_cause((hf_snd_id)id));
  return (int)strlen(out);
}

int hf_bridge_stage_weapon_styles(hf_bridge *br) {
  if (!br->running) return 0;
  return hf_battle_stage_weapon_styles(&br->battle);
}

int hf_bridge_stage_blast(hf_bridge *br, float radius, int strength, float age) {
  if (!br->running) return 0;
  return hf_battle_stage_blast(&br->battle, radius, strength, age);
}

// ── snapshot ─────────────────────────────────────────────────────────────────

typedef struct {
  float *f;
  int32_t *i;
  int fn, fc, in, ic;
} writer;

static void wf(writer *w, float v) {
  if (w->fn < w->fc) w->f[w->fn++] = v;
}
static void wi(writer *w, int32_t v) {
  if (w->in < w->ic) w->i[w->in++] = v;
}
static void wpad(writer *w, int n) {
  for (int k = 0; k < n; k++) wf(w, 0.0f);
}

// A colour as four floats, so the reader never has to guess a packing.
static void wcol(writer *w, SDL_FColor c) {
  wf(w, c.r);
  wf(w, c.g);
  wf(w, c.b);
  wf(w, c.a);
}

static uint32_t ship_flags(const hf_battle *b, const hf_enemy *e, bool is_player) {
  uint32_t f = 0;
  if (is_player) f |= HF_SHIPF_PLAYER;
  if (e) {
    if (e->tier == HF_TIER_BOSS) f |= HF_SHIPF_BOSS;
    if (e->tier == HF_TIER_ELITE) f |= HF_SHIPF_ELITE;
    if (hf_faction_is_living((hf_faction)e->ship.design->faction)) f |= HF_SHIPF_ORGANIC;
    if (e->fire_cd > 0.0f && e->fire_rate > 0.0f && e->fire_cd > e->fire_rate - 0.12f) f |= HF_SHIPF_FIRING;
  }
  return f;
}

// Emits one ship: its float record and the matching integer mirror.
//
// `design_slot` names the shared pristine artwork for this hull, `own_slot`
// the private copy it will grow once it is damaged. Two handles rather than
// one because the pristine sprite is shared by every ship of a design — one
// texture for all of them — while a holed hull needs its own.
static void write_ship(hf_bridge *br, writer *w, const hf_ship *s, const hf_enemy *e, bool is_player,
                       int design_slot, int own_slot) {
  if (!s->design) return;
  const hf_ship_design *d = s->design;

  const hf_sprite *spr = hf_ship_sprite(s);
  int handle = HF_SPRITE_NONE;
  if (spr) {
    const bool pristine = (spr == d->sprite);
    handle = pristine ? (int)(HF_SPRITE_DESIGN_BASE + design_slot) : own_slot;
    sprite_claim(br, handle, spr, d->normal, pristine ? 0 : s->n_alive, s, ship_health_stamp(s));
  }

  const uint32_t flags = ship_flags(&br->battle, e, is_player);

  wf(w, s->x);
  wf(w, s->y);
  wf(w, s->rot * 57.29578f);
  wf(w, d->world_per_px);
  wf(w, 1.0f);
  wf(w, 1.0f);
  wf(w, 1.0f);
  wf(w, 1.0f);
  wf(w, (float)s->shield_state);
  wf(w, s->shield_max > 0.0f ? s->shield / s->shield_max : 0.0f);
  wf(w, hf_ship_hull_fraction(s));
  wf(w, s->flash);
  wf(w, s->burn);
  wf(w, e ? e->spawn_anim : 0.0f);
  wf(w, d->length * 0.5f);
  wf(w, s->vx);
  wf(w, s->vy);
  wf(w, d->length);
  wf(w, s->shield_hit);
  wf(w, d->world_per_px);
  wf(w, s->shield_break);
  wf(w, s->shield_max);
  // The hull's last second, as a fraction of the fuse. Clamped rather than
  // passed through: `fuse` is set to HF_BREAK_FUSE when the structure fails and
  // counted down by dt, so a value outside [0, 1] would mean this is reading
  // the wrong float rather than that a hull is breaking unusually hard.
  {
    const float fuse = s->fuse > 0.0f ? s->fuse / HF_BREAK_FUSE : 0.0f;
    wf(w, fuse < 0.0f ? 0.0f : (fuse > 1.0f ? 1.0f : fuse));
  }
  wf(w, hf_ship_manoeuvre(s));
  wf(w, s->drive);
  wf(w, s->steer);

  wi(w, handle);
  wi(w, (int32_t)flags);
  wi(w, e ? (int32_t)e->tier : 0);
  wi(w, e ? (int32_t)e->design_idx : -1);
  wi(w, (int32_t)d->faction);
  wi(w, (int32_t)d->size);
  wi(w, (int32_t)d->material);
  wi(w, s->n_alive);
}

int hf_bridge_snapshot(hf_bridge *br, float *f32, int f32_cap, int32_t *i32, int i32_cap) {
  if (!br->running || !f32 || !i32) return 0;
  hf_battle *b = &br->battle;

  sprites_begin_frame(br);

  writer w = {f32, i32, 0, f32_cap, 0, i32_cap};

  // The counts go in first but are only known at the end, so the header is
  // written as a placeholder and patched once everything has been counted.
  const int header_at = w.fn;
  wpad(&w, HF_SNAP_HEADER);

  const int camera_at = w.fn;
  wf(&w, b->cam_x);
  wf(&w, b->cam_y);
  wf(&w, b->zoom);
  wf(&w, b->shake);
  wf(&w, b->flash);
  wf(&w, b->time);
  wf(&w, b->run_time);
  wf(&w, b->level_banner);

  const int stats_at = w.fn;
  const float hull = hf_ship_hull_fraction(&b->player);
  wf(&w, hull);
  wf(&w, b->player.shield_max > 0.0f ? b->player.shield / b->player.shield_max : 0.0f);
  wf(&w, (float)b->player.shield_state);
  wf(&w, b->player.armor_max > 0.0f ? b->player.armor / b->player.armor_max : 0.0f);
  wf(&w, (float)b->level);
  wf(&w, b->xp_next > 0.0f ? b->xp / b->xp_next : 0.0f);
  wf(&w, (float)b->kills);
  wf(&w, (float)b->mods_destroyed);
  wf(&w, (float)b->chunks_detached);
  wf(&w, (float)b->bosses_killed);
  wf(&w, b->survived_time);
  wf(&w, b->phase_power);
  wf(&w, (float)b->n_weapons);
  wf(&w, (float)b->pending_levels);
  wf(&w, (float)b->chests_opened);
  wf(&w, (float)b->elites_spawned);
  {
    // The absolute pools, for the panel that shows numbers rather than bars.
    float hp = 0.0f, hp_max = 0.0f;
    const hf_ship_design *d = b->player.design;
    for (int i = 0; d && i < d->n_mods; i++) {
      // The *instance's* ceiling, not the design's: a hull that has been scaled
      // by the run's upgrades has more hit points per module than the table row
      // it was built from, and dividing by the table reads over a hundred per
      // cent — which it did, by ten points, the first time this was drawn.
      hp_max += (float)b->player.hp_ceil[i];
      if (b->player.alive[i]) hp += (float)b->player.hp[i];
    }
    wf(&w, hp);
    wf(&w, hp_max);
    wf(&w, b->player.shield);
    wf(&w, b->player.shield_max);
  }
  wf(&w, b->progression ? 1.0f : 0.0f);

  // ── ships ──
  int n_ships = 0;
  // Kept so the ripple section can be written after everything else while
  // staying in the same order as the ships themselves: a ripple is read by
  // index next to its ship, which only works if the two orders match.
  const hf_ship *ship_refs[HF_SNAP_MAX_SHIPS];
  // The player's hull is its own design, not one of the enemy roster, so its
  // pristine artwork needs a handle past the end of the roster.
  const int player_design_slot = b->n_designs;
  if (!b->player.destroyed && b->player.design && b->player_design.sprite) {
    write_ship(br, &w, &b->player, NULL, true, player_design_slot, HF_SPRITE_PLAYER_BASE);
    ship_refs[n_ships++] = &b->player;
    // Her mounts' own art, one handle per mount, in the player's own range. No
    // ship is passed, because a patch is not a hull: it has no module grid and
    // must not be given a damage mask.
    for (int h = 0; h < b->player_design.n_hardpoints && h < HF_HARDPOINT_MAX; h++) {
      const hf_sprite *patch = b->player_design.mount_art[h];
      if (patch) sprite_claim(br, HF_SPRITE_PLAYER_BASE + 1 + h, patch, NULL, 0, NULL, 0);
    }
  }
  for (int i = 0; i < HF_ENEMY_MAX; i++) {
    const hf_enemy *e = &b->enemies.items[i];
    if (!e->alive || e->ship.destroyed || !e->ship.design) continue;
    write_ship(br, &w, &e->ship, e, false, (int)e->design_idx, (int)(HF_SPRITE_ENEMY_BASE + i));
    ship_refs[n_ships++] = &e->ship;
  }

  // ── projectiles ──
  int n_shots = 0;
  for (int i = 0; i < HF_PROJ_MAX; i++) {
    const hf_proj *p = &b->shots.items[i];
    if (!p->alive) continue;
    wf(&w, p->x);
    wf(&w, p->y);
    wf(&w, p->px);
    wf(&w, p->py);
    wf(&w, p->vx);
    wf(&w, p->vy);
    wcol(&w, p->color);
    wf(&w, p->radius);
    // The fraction of its flight this round has left, not the seconds. The
    // renderers fade a round in as it leaves the barrel and out as it expires —
    // "плавное затухание стрельбы" — and a fade needs to know how far through
    // its life a round is, which seconds alone cannot say: an autocannon's
    // round lives a third as long as a lance's.
    wf(&w, p->life_max > 0.0f ? p->life / p->life_max : 0.0f);
    wf(&w, (float)p->kind);
    wf(&w, p->spin);
    wi(&w, (int32_t)p->from_player);
    wi(&w, (int32_t)p->kind);
    wi(&w, (int32_t)(p->damage * 10.0f));
    wi(&w, (int32_t)p->style);
    n_shots++;
  }

  // ── muzzle flashes ──
  //
  // Resolved here for the same reason the damage picture is: the rule about
  // which barrel a volley left from is simulation knowledge, and a host that
  // worked it out again would be a second copy of that rule. See HF_SNAP_FLASH.
  int n_flashes = 0;
  {
    const hf_battle *b = &br->battle;
    const hf_ship_design *d = &b->player_design;
    const float rot = b->player.rot;

    for (int i = 0; i < b->n_weapons && n_flashes < HF_SNAP_MAX_FLASH; i++) {
      const hf_weapon *wp = &b->weapons[i];
      if (wp->flash <= 0.0f) continue;
      const hf_weapon_def *def = &HF_WEAPONS[wp->id];

      // Calibre: the size follows the round the gun fires rather than the size
      // of the ship carrying it, so a fighter with a plasma cannon still looks
      // like it is carrying something enormous.
      const float cal = 4.0f + def->radius * 1.5f + def->damage * 0.05f;

      // The hardpoints, so the flash is where the barrel is. Only the barrel
      // that actually fired gets the full flash; the rest get a quarter of it,
      // which is what keeps a two-gun hull reading as two guns rather than as
      // one lamp with two bulbs.
      int shown = 0;
      for (int m = 0; m < d->n_mods && shown < 4 && n_flashes < HF_SNAP_MAX_FLASH; m++) {
        if (d->mods[m].kind != HF_CELL_WEAPON) continue;
        if (!b->player.alive[m]) continue;
        const bool fired = ((int)wp->muzzle == shown);
        shown++;

        // The module's offset, rotated into the world. cos/sin of the hull's
        // angle, rather than degrees and back: rot is radians everywhere else.
        const float c = cosf(rot), sn = sinf(rot);
        const float lx = d->mods[m].wx, ly = d->mods[m].wy;
        const float ox = lx * c - ly * sn;
        const float oy = lx * sn + ly * c;

        wf(&w, b->player.x + ox);
        wf(&w, b->player.y + oy);
        wf(&w, wp->aim);
        wf(&w, cal);
        // Colour is 0..1 in a snapshot, like every other colour in it: the
        // particle section writes SDL_FColor straight through, and SDL_FColor is
        // already 0..1. The weapon table keeps `int rgb[3]` in 0..255 because
        // that is what the C renderer wants, and writing it here without
        // dividing was a silent break of that convention.
        //
        // Silent is the word. Godot's Color(r, g, b) takes 0..1 and clamps, so
        // 255 came out as 1.0 and *every* muzzle flash in the Godot build was
        // drawn pure white: the amber autocannon, the blue railgun and the cyan
        // ion all looked identical at exactly the moment the player is supposed
        // to tell them apart by. The C build was unaffected, because it reads
        // the struct and never goes through here.
        wf(&w, (float)def->rgb[0] / 255.0f);
        wf(&w, (float)def->rgb[1] / 255.0f);
        wf(&w, (float)def->rgb[2] / 255.0f);
        wf(&w, fired ? wp->flash : wp->flash * 0.25f);
        wf(&w, (float)def->pattern);
        wf(&w, (float)def->pellets);
        wf(&w, def->spread_rad);
        wf(&w, fired ? 1.0f : 0.0f);
        n_flashes++;
      }
    }

    // And the enemy's guns, which had no flash at all before this: the section
    // was built from the player's weapons and nothing else, so incoming fire
    // could be read from the round's style and never from a flash. Half of
    // "tell what is being shot at you" was simply missing.
    //
    // An enemy has no weapon slots to resolve against, so it gets one record
    // at the nose — the same place its round leaves from, so the flash and the
    // shot agree — sized from the hull rather than from a gun, because the
    // round is the hull's own. The colour is the enemy round's colour, so a
    // flash and the thing it threw are the same colour.
    for (int i = 0; i < HF_ENEMY_MAX && n_flashes < HF_SNAP_MAX_FLASH; i++) {
      const hf_enemy *e = &b->enemies.items[i];
      if (!e->alive || e->ship.destroyed || e->muzzle <= 0.0f) continue;
      const hf_ship *s = &e->ship;
      const hf_ship_design *ed = s->design;
      if (!ed) continue;
      const float cal = 3.0f + ed->length * 0.035f;
      wf(&w, s->x + sinf(s->rot) * ed->length * 0.45f);
      wf(&w, s->y - cosf(s->rot) * ed->length * 0.45f);
      wf(&w, s->rot);
      wf(&w, cal);
      wf(&w, 255.0f / 255.0f);
      wf(&w, 128.0f / 255.0f);
      wf(&w, 96.0f / 255.0f);
      wf(&w, e->muzzle);
      wf(&w, (float)HF_SPREAD_CONE);
      wf(&w, 1.0f);
      wf(&w, 0.05f);
      wf(&w, 1.0f);
      n_flashes++;
    }
  }

  // ── particles ──
  int n_fx = 0;
  for (int i = 0; i < HF_FX_MAX; i++) {
    const hf_fx *p = &b->fx.items[i];
    if (p->life <= 0.0f) continue;
    wf(&w, p->x);
    wf(&w, p->y);
    wf(&w, p->vx);
    wf(&w, p->vy);
    wcol(&w, p->color);
    wf(&w, p->size);
    wf(&w, p->life_max > 0.0f ? p->life / p->life_max : 0.0f);
    // Seconds and radius-per-life, so a renderer can tell a spark from a cloud
    // without owning a copy of the emission table. See the note on HF_SF_LIFE_MAX.
    wf(&w, p->life_max);
    wf(&w, p->growth);
    wi(&w, (int32_t)p->kind);
    n_fx++;
  }

  // ── wreckage ──
  int n_debris = 0;
  for (int i = 0; i < HF_DEBRIS_MAX; i++) {
    const hf_debris *d = &b->debris.items[i];
    if (!d->alive || !d->sprite) continue;
    const int handle = (int)(HF_SPRITE_DEBRIS_BASE + i);
    sprite_claim(br, handle, d->sprite, NULL, 0, NULL, 0);
    wf(&w, d->x);
    wf(&w, d->y);
    wf(&w, d->rot * 57.29578f);
    wf(&w, d->world_per_px);
    wf(&w, d->life);
    wf(&w, d->life_max);
    wf(&w, d->burn);
    wf(&w, (float)d->sprite->w);
    wf(&w, (float)d->sprite->h);
    wi(&w, handle);
    n_debris++;
  }

  // ── blast fronts ──
  int n_shocks = 0;
  for (int i = 0; i < HF_SHOCK_MAX; i++) {
    const hf_shock *s = &b->shocks[i];
    if (!s->alive) continue;
    wf(&w, s->x);
    wf(&w, s->y);
    wf(&w, s->radius);
    wf(&w, s->max_radius);
    wf(&w, s->life);
    wf(&w, s->life_max);
    wf(&w, s->flesh ? 1.0f : 0.0f);
    wf(&w, s->damage);
    n_shocks++;
  }

  // ── beams and arcs ──
  int n_shotfx = 0;
  for (int i = 0; i < HF_SHOTFX_MAX; i++) {
    const hf_shotfx *s = &b->shotfx[i];
    if (!s->alive) continue;
    wf(&w, s->x0);
    wf(&w, s->y0);
    wf(&w, s->x1);
    wf(&w, s->y1);
    wcol(&w, s->color);
    wf(&w, s->width);
    wf(&w, s->life_max > 0.0f ? s->life / s->life_max : 0.0f);
    wi(&w, (int32_t)s->kind);
    n_shotfx++;
  }

  // ── escort drones ──
  int n_drones = 0;
  for (int i = 0; i < HF_DRONE_MAX; i++) {
    const hf_drone *d = &b->drones[i];
    if (!d->alive) continue;
    wf(&w, b->player.x + cosf(d->angle) * d->radius);
    wf(&w, b->player.y + sinf(d->angle) * d->radius);
    wf(&w, d->angle);
    wf(&w, d->radius);
    wf(&w, d->cd <= 0.0f ? 1.0f : 0.0f);
    wf(&w, 0.0f);
    n_drones++;
  }

  // ── salvage on the floor ──
  int n_loot = 0;
  for (int i = 0; i < HF_LOOT_MAX && n_loot < HF_SNAP_MAX_LOOT; i++) {
    const hf_loot *l = &b->loot.items[i];
    if (!l->alive) continue;
    wf(&w, l->x);
    wf(&w, l->y);
    switch (l->kind) {
      case HF_LOOT_CORE: wf(&w, 1.0f); wf(&w, 0.72f); wf(&w, 0.28f); break;
      case HF_LOOT_PART: wf(&w, 0.55f); wf(&w, 0.82f); wf(&w, 1.0f); break;
      default: wf(&w, 0.72f); wf(&w, 0.76f); wf(&w, 0.82f); break;
    }
    wi(&w, (int32_t)l->kind);
    wi(&w, (int32_t)l->value);
    n_loot++;
  }

  // ── shield ripples ──
  //
  // One fixed record per ship, in ship order, so the reader indexes it beside
  // the hull it belongs to. A ripple that is not live is written as faded
  // rather than packed out: a fixed stride needs no cursor and cannot drift,
  // and the reader's rule — draw only what has age < 1 and power > 0 — is then
  // exactly the writer's rule.
  for (int s = 0; s < n_ships; s++) {
    const hf_ship *ship = ship_refs[s];
    for (int r = 0; r < HF_SHIELD_RIPPLES; r++) {
      const hf_shield_ripple *rip = &ship->ripples[r];
      const bool live = ship->shield_max > 0.0f && rip->power > 0.0f && rip->age < 1.0f;
      wf(&w, live ? rip->lx : 0.0f);
      wf(&w, live ? rip->ly : 0.0f);
      wf(&w, live ? rip->age : 1.0f);
      wf(&w, live ? rip->power : 0.0f);
    }
  }

  // ── hangar-launched craft ──
  //
  // Written last because the section was added last; the reader finds it by
  // walking the counts, so its position is whatever the sum says it is.
  int n_strike = 0;
  for (int i = 0; i < HF_STRIKE_MAX; i++) {
    const hf_strike *c = &b->strikes.items[i];
    if (!c->alive) continue;
    wf(&w, c->x);
    wf(&w, c->y);
    wf(&w, c->vx);
    wf(&w, c->vy);
    wf(&w, c->rot * 57.29578f);
    // Health as a fraction: all the renderer does with it is decide how bright
    // to draw the craft, and a fraction survives the pool's hp changing.
    wf(&w, c->hp > 0.0f ? (c->hp > 14.0f ? 1.0f : c->hp / 14.0f) : 0.0f);
    wf(&w, c->life > 0.0f ? (c->life > 12.0f ? 1.0f : c->life / 12.0f) : 0.0f);
    wf(&w, c->clear);
    wi(&w, c->from_player ? 1 : 0);
    wi(&w, 0);
    n_strike++;
  }

  // Patch the header now that the counts are real.
  f32[header_at + HF_SH_VERSION] = (float)HF_SNAP_VERSION;
  f32[header_at + HF_SH_N_SHIPS] = (float)n_ships;
  f32[header_at + HF_SH_N_SHOTS] = (float)n_shots;
  f32[header_at + HF_SH_N_FX] = (float)n_fx;
  f32[header_at + HF_SH_N_DEBRIS] = (float)n_debris;
  f32[header_at + HF_SH_N_SHOCKS] = (float)n_shocks;
  f32[header_at + HF_SH_N_SHOTFX] = (float)n_shotfx;
  f32[header_at + HF_SH_N_DRONES] = (float)n_drones;
  f32[header_at + HF_SH_N_LOOT] = (float)n_loot;
  f32[header_at + HF_SH_OUTCOME] = (float)b->outcome;
  f32[header_at + HF_SH_PAUSED] = hf_battle_paused(b) ? 1.0f : 0.0f;
  f32[header_at + HF_SH_LEVEL] = (float)b->level_index;
  f32[header_at + HF_SH_GROWTH] = (float)b->growth_step;
  f32[header_at + HF_SH_LEVEL_TIME] = b->level_time;
  f32[header_at + HF_SH_BOSS_ALIVE] = (float)b->boss_enemy;
  f32[header_at + HF_SH_ORGANIC] = b->organic_level ? 1.0f : 0.0f;
  f32[header_at + HF_SH_N_STRIKE] = (float)n_strike;
  f32[header_at + HF_SH_N_FLASH] = (float)n_flashes;

  // Diagnostics from the sections that were written; used by the tests that
  // check a snapshot is self-consistent.
  (void)camera_at;
  (void)stats_at;

  br->f32_n = w.fn;
  br->i32_n = w.in;
  return w.fn;
}

bool hf_bridge_sprite_meta(hf_bridge *br, int handle, int32_t meta[4]) {
  if (handle <= HF_SPRITE_NONE || handle >= HF_SPRITE_MAX) return false;
  const hf_sprite_slot *s = &br->slots[handle];
  if (!s->used || !s->spr) return false;
  meta[0] = s->w;
  meta[1] = s->h;
  meta[2] = (int32_t)(s->version & 0x7FFFFFFF);
  meta[3] = (int32_t)(s->version >> 31);
  return true;
}

bool hf_bridge_sprite_pixels(hf_bridge *br, int handle, uint8_t *out) {
  if (handle <= HF_SPRITE_NONE || handle >= HF_SPRITE_MAX || !out) return false;
  const hf_sprite_slot *s = &br->slots[handle];
  if (!s->used || !s->spr) return false;
  return sprite_read_rgba(br, s->spr, out);
}

bool hf_bridge_sprite_normal(hf_bridge *br, int handle, uint8_t *out) {
  if (handle <= HF_SPRITE_NONE || handle >= HF_SPRITE_MAX || !out) return false;
  const hf_sprite_slot *s = &br->slots[handle];
  if (!s->used || !s->nrm) return false;
  return sprite_read_rgba(br, s->nrm, out);
}

bool hf_bridge_design_normal(hf_bridge *br, int design_idx, int32_t meta[4], uint8_t *out) {
  if (!br->running) return false;
  const hf_battle *b = &br->battle;
  const hf_ship_design *d = NULL;
  if (design_idx >= 0 && design_idx < b->n_designs) d = &b->designs[design_idx];
  else if (design_idx == b->n_designs) d = &b->player_design;
  if (!d || !d->normal) return false;
  meta[0] = d->normal->w;
  meta[1] = d->normal->h;
  meta[2] = (int32_t)d->faction;
  meta[3] = (int32_t)d->size;
  if (!out) return true;
  return sprite_read_rgba(br, d->normal, out);
}

bool hf_bridge_sprite_mask(hf_bridge *br, int handle, int32_t meta[4], uint8_t *out) {
  if (!br || handle <= HF_SPRITE_NONE || handle >= HF_SPRITE_MAX) return false;
  const hf_sprite_slot *s = &br->slots[handle];
  if (!s->used || s->mask <= 0 || s->mask >= HF_MASK_SLOTS) return false;
  const hf_damage_mask *m = &br->masks[s->mask];
  if (!m->ready || m->owner != (int16_t)handle) return false;
  meta[0] = m->gw;
  meta[1] = m->gh;
  meta[2] = m->margin;
  meta[3] = m->hit ? -m->px_per_cell : m->px_per_cell;
  if (out) {
    const size_t n = (size_t)m->gw * (size_t)m->gh * 4u;
    memcpy(out, m->rgba, n);
  }
  return true;
}

bool hf_bridge_design_sprite(hf_bridge *br, int design_idx, int32_t meta[4], uint8_t *out) {
  if (!br->running) return false;
  const hf_battle *b = &br->battle;
  const hf_ship_design *d = NULL;
  if (design_idx >= 0 && design_idx < b->n_designs) d = &b->designs[design_idx];
  else if (design_idx == b->n_designs) d = &b->player_design;
  if (!d || !d->sprite) return false;
  meta[0] = d->sprite->w;
  meta[1] = d->sprite->h;
  meta[2] = (int32_t)d->faction;
  meta[3] = (int32_t)d->size;
  if (!out) return true;
  return sprite_read_rgba(br, d->sprite, out);
}

// ── the modal screens ────────────────────────────────────────────────────────

// Strings cross back through `copy_out`, which is defined with the card names
// further down: the picker needs it here because it names weapons that no card
// is offering.
static int copy_out(const char *src, char *out, int cap);

// ── the mount picker ─────────────────────────────────────────────────────────

int hf_bridge_fit_state(hf_bridge *br, int32_t *out, int cap) {
  if (!br->running || !out) return 0;
  const hf_battle *b = &br->battle;
  if (cap < HF_UI_FIT_CAP) return 0;

  const bool mod = b->open_choosing && b->pending_mod < HF_WMOD_COUNT;
  const bool waiting = b->open_choosing && b->pending_weapon < HF_WPN_COUNT;
  const hf_weapon_def *pending = waiting ? &HF_WEAPONS[b->pending_weapon] : NULL;
  const hf_wmod_def *pending_mod = mod ? &HF_WMODS[b->pending_mod] : NULL;
  const int *pending_rgb = pending ? pending->rgb : (pending_mod ? pending_mod->rgb : NULL);

  out[0] = b->open_choosing ? 1 : 0;
  out[1] = waiting ? (int32_t)b->pending_weapon : (mod ? (int32_t)b->pending_mod : -1);
  out[2] = mod ? HF_CARD_WEAPON_MOD : HF_CARD_WEAPON_NEW;
  out[3] = b->n_weapons;
  out[4] = HF_WEAPON_SLOTS;
  out[5] = pending_rgb ? pending_rgb[0] : 200;
  out[6] = pending_rgb ? pending_rgb[1] : 200;
  out[7] = pending_rgb ? pending_rgb[2] : 200;
  out[8] = pending ? (int32_t)pending->rarity : 0;

  for (int i = 0; i < HF_WEAPON_SLOTS; i++) {
    int32_t *r = out + HF_UI_FIT_HEADER + i * HF_UI_FIT_STRIDE;
    memset(r, 0, sizeof(int32_t) * HF_UI_FIT_STRIDE);
    if (i >= b->n_weapons) {
      r[0] = -1; // empty
      continue;
    }
    const hf_weapon *w = &b->weapons[i];
    const bool known = w->id < HF_WPN_COUNT;
    const hf_weapon_def *d = known ? &HF_WEAPONS[w->id] : NULL;
    r[0] = known ? (int32_t)w->id : -1;
    r[1] = (int32_t)HF_CARD_WEAPON_NEW;
    r[2] = (int32_t)w->level;
    r[3] = d ? (int32_t)d->mount : 0;
    r[4] = d ? d->rgb[0] : 200;
    r[5] = d ? d->rgb[1] : 200;
    r[6] = d ? d->rgb[2] : 200;
    r[7] = d ? (int32_t)d->rarity : 0;
    r[8] = (int32_t)hf_weapon_all_mods(w);
  }
  return HF_UI_FIT_CAP;
}

void hf_bridge_fit_place(hf_bridge *br, int slot) {
  if (!br->running || !br->battle.open_choosing) return;
  hf_battle_place_weapon(&br->battle, slot);
}

void hf_bridge_decline(hf_bridge *br) {
  if (!br->running) return;
  hf_battle_decline(&br->battle);
}

int hf_bridge_weapon_name(int id, char *out, int cap) {
  if (id < 0 || id >= HF_WPN_COUNT) return -1;
  return copy_out(HF_WEAPONS[id].name, out, cap);
}

int hf_bridge_weapon_desc(int id, char *out, int cap) {
  if (id < 0 || id >= HF_WPN_COUNT) return -1;
  return copy_out(HF_WEAPONS[id].short_name, out, cap);
}

int hf_bridge_player_mounts(hf_bridge *br, float *out, int cap) {
  if (!br->running || !out) return 0;
  const hf_ship *p = &br->battle.player;
  if (!p->design) return 0;

  int n = 0;
  for (int i = 0; i < p->design->n_mods && n * 2 + 1 < cap; i++) {
    const hf_module *m = &p->design->mods[i];
    if (m->kind != HF_CELL_WEAPON) continue;
    // A mount that has been shot off is not a place to put a gun: the picker
    // says where the hull's guns are, and a hole in the hull is not one.
    if (!p->alive[i]) continue;
    out[n * 2 + 0] = m->wx;
    out[n * 2 + 1] = m->wy;
    n++;
  }
  return n;
}

bool hf_bridge_debug_fit(hf_bridge *br, int weapon_id) {
  if (!br->running) return false;
  if (weapon_id < 0 || weapon_id >= HF_WPN_COUNT) return false;
  if (!br->battle.player.design) return false;
  br->battle.pending_weapon = (uint8_t)weapon_id;
  br->battle.open_choosing = true;
  return true;
}

bool hf_bridge_debug_wound(hf_bridge *br, float frac) {
  if (!br->running) return false;
  hf_battle *b = &br->battle;
  int best = -1;
  float best_d2 = 1e18f;
  for (int i = 0; i < HF_ENEMY_MAX; i++) {
    hf_enemy *e = &b->enemies.items[i];
    if (!e->alive || e->ship.destroyed || !e->ship.design) continue;
    if (e->ship.n_alive < 8) continue;
    const float dx = e->ship.x - b->player.x, dy = e->ship.y - b->player.y;
    const float d2 = dx * dx + dy * dy;
    if (d2 < best_d2) {
      best_d2 = d2;
      best = i;
    }
  }
  if (best < 0) return false;
  hf_enemy *e = &b->enemies.items[best];
  const hf_ship_design *d = e->ship.design;
  const int want = (int)((float)d->n_mods * (frac < 0.1f ? 0.1f : (frac > 0.95f ? 0.95f : frac)));
  hf_rng rng;
  hf_rng_seed(&rng, 11, 0x5c);
  // One module at a time, and the loop stops the moment enough of them are
  // gone: the point is a hull with holes in it, not a hull that has died.
  for (int i = 0; i < d->n_mods && e->ship.n_alive > want && !e->ship.destroyed; i++) {
    if (!e->ship.alive[i]) continue;
    const hf_module *m = &d->mods[i];
    // The module's own place on the hull, turned with the hull. Without the
    // rotation this fired sixty shells at a point that is only the module's
    // position when the ship happens to point north — and on a hull under way it
    // is somewhere else entirely, usually off the ship, where it does nothing at
    // all. Measured: the dump's field came back with every module on every hull
    // alive, which is what a shot into empty space looks like.
    const float cr = cosf(e->ship.rot), sr = sinf(e->ship.rot);
    const float wx = e->ship.x + m->wx * cr - m->wy * sr;
    const float wy = e->ship.y + m->wx * sr + m->wy * cr;
    for (int t = 0; t < 60 && e->ship.alive[i]; t++) {
      hf_ship_damage(&e->ship, br->gfx.ren, wx, wy, 400.0f, 0.0f, 1.0f, &rng, HF_PEN_HEAVY);
    }
  }
  return e->ship.n_alive < d->n_mods;
}

bool hf_bridge_debug_break(hf_bridge *br) {
  if (!br->running) return false;
  hf_battle *b = &br->battle;
  int best = -1;
  float best_d2 = 1e18f;
  for (int i = 0; i < HF_ENEMY_MAX; i++) {
    hf_enemy *e = &b->enemies.items[i];
    if (!e->alive || e->ship.destroyed || !e->ship.design) continue;
    const float dx = e->ship.x - b->player.x, dy = e->ship.y - b->player.y;
    const float d2 = dx * dx + dy * dy;
    if (d2 < best_d2) {
      best_d2 = d2;
      best = i;
    }
  }
  if (best < 0) return false;
  hf_enemy *e = &b->enemies.items[best];
  const hf_ship_design *d = e->ship.design;
  int hit = 0;
  for (int i = 0; i < d->n_mods && !e->ship.destroyed && e->ship.fuse <= 0.0f; i++) {
    if (d->mods[i].kind != HF_CELL_BRIDGE || !e->ship.alive[i]) continue;
    const hf_module *m = &d->mods[i];
    for (int t = 0; t < 200 && e->ship.alive[i]; t++) {
      hf_rng rng;
      hf_rng_seed(&rng, 3, 0x21);
      hf_ship_damage(&e->ship, br->gfx.ren, e->ship.x + m->wx, e->ship.y + m->wy, 400.0f, 0.0f, 1.0f, &rng,
                     HF_PEN_HEAVY);
    }
    hit++;
  }
  return hit > 0;
}

void hf_bridge_set_interactive(hf_bridge *br, bool on) {
  if (!br->running) return;
  br->battle.interactive = on;
}

bool hf_bridge_interactive(hf_bridge *br) { return br->running && br->battle.interactive; }

static float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

bool hf_bridge_debug_shield(hf_bridge *br, const float *pose, int n) {
  if (!br->running || !pose || n < 5) return false;
  hf_ship *s = &br->battle.player;
  if (s->destroyed || !s->design || s->shield_max <= 0.0f) return false;

  s->shield = clamp01(pose[0]) * s->shield_max;
  const int state = (int)pose[1];
  s->shield_state = (uint8_t)(state < 0 ? 0 : (state > 3 ? 3 : state));
  s->shield_break = clamp01(pose[2]);
  s->shield_hit = clamp01(pose[3]);

  // Newest first, matching the ring the damage code writes: a ripple the reader
  // cannot see because a newer one overwrote it is not posed at all.
  int nr = (int)pose[4];
  if (nr < 0) nr = 0;
  if (nr > HF_SHIELD_RIPPLES) nr = HF_SHIELD_RIPPLES;
  s->ripple_cursor = 0;
  for (int i = 0; i < HF_SHIELD_RIPPLES; i++) {
    hf_shield_ripple *rip = &s->ripples[i];
    if (i >= nr || 5 + (i + 1) * 4 > n) {
      rip->lx = 0.0f;
      rip->ly = 0.0f;
      rip->age = 1.0f;
      rip->power = 0.0f;
      continue;
    }
    const float *r = pose + 5 + i * 4;
    rip->lx = r[0];
    rip->ly = r[1];
    rip->age = clamp01(r[2]);
    rip->power = clamp01(r[3]);
  }
  return true;
}

// Fills one card's worth of interface data into `out`: the raw card, plus the
// colour and rarity the table carries so the screen does not have to know the
// weapon list.
static void card_record(const hf_card *c, int32_t *out) {
  out[0] = (int32_t)c->kind;
  out[1] = (int32_t)c->id;
  out[2] = (int32_t)c->level;
  out[3] = (int32_t)c->slot;
  const int *rgb = NULL;
  int rarity = 0, max_level = 0;
  if (c->kind == HF_CARD_PASSIVE) {
    if (c->id < HF_PAS_COUNT) {
      rgb = HF_PASSIVES[c->id].rgb;
      max_level = HF_PASSIVES[c->id].max_level;
    }
  } else if (c->kind == HF_CARD_WEAPON_MOD) {
    if (c->id < HF_WMOD_COUNT) rgb = HF_WMODS[c->id].rgb;
    max_level = hf_card_max_level(c);
  } else {
    if (c->id < HF_WPN_COUNT) {
      rgb = HF_WEAPONS[c->id].rgb;
      rarity = (int)HF_WEAPONS[c->id].rarity;
      max_level = HF_WEAPON_MAX_LEVEL;
    }
  }
  out[4] = rgb ? rgb[0] : 200;
  out[5] = rgb ? rgb[1] : 200;
  out[6] = rgb ? rgb[2] : 200;
  out[7] = rarity;
  out[8] = max_level;
}

int hf_bridge_card_state(hf_bridge *br, int32_t *out, int cap) {
  if (!br->running || !out) return 0;
  const hf_battle *b = &br->battle;
  const int need = HF_UI_CARD_HEADER + HF_UI_CARD_MAX * HF_UI_CARD_STRIDE;
  if (cap < need) return 0;

  const int n = b->choosing ? HF_CARD_CHOICES : 0;
  out[0] = b->choosing ? 1 : 0;
  out[1] = n;
  out[2] = b->level;
  out[3] = b->pending_levels;
  out[4] = b->n_weapons;
  for (int i = 0; i < n; i++) card_record(&b->cards[i], out + HF_UI_CARD_HEADER + i * HF_UI_CARD_STRIDE);
  return need;
}

void hf_bridge_card_choose(hf_bridge *br, int index) {
  if (!br->running || !br->battle.choosing) return;
  if (index < 0 || index >= HF_CARD_CHOICES) return;
  hf_battle_choose(&br->battle, index);
}

static int copy_out(const char *src, char *out, int cap) {
  if (!out || cap <= 0) return -1;
  if (!src) {
    out[0] = '\0';
    return 0;
  }
  int n = 0;
  while (src[n] && n < cap - 1) {
    out[n] = src[n];
    n++;
  }
  out[n] = '\0';
  return n;
}

int hf_bridge_card_name(hf_bridge *br, int index, char *out, int cap) {
  if (!br->running || !br->battle.choosing) return -1;
  if (index < 0 || index >= HF_CARD_CHOICES) return -1;
  const hf_card *c = &br->battle.cards[index];
  if (c->kind == HF_CARD_PASSIVE) {
    return c->id < HF_PAS_COUNT ? copy_out(HF_PASSIVES[c->id].name, out, cap) : -1;
  }
  if (c->kind == HF_CARD_WEAPON_MOD) {
    return c->id < HF_WMOD_COUNT ? copy_out(HF_WMODS[c->id].name, out, cap) : -1;
  }
  return c->id < HF_WPN_COUNT ? copy_out(HF_WEAPONS[c->id].name, out, cap) : -1;
}

int hf_bridge_card_desc(hf_bridge *br, int index, char *out, int cap) {
  if (!br->running || !br->battle.choosing) return -1;
  if (index < 0 || index >= HF_CARD_CHOICES) return -1;
  const hf_card *c = &br->battle.cards[index];
  if (c->kind == HF_CARD_PASSIVE) {
    return c->id < HF_PAS_COUNT ? copy_out(HF_PASSIVES[c->id].desc, out, cap) : -1;
  }
  if (c->kind == HF_CARD_WEAPON_MOD) {
    return c->id < HF_WMOD_COUNT ? copy_out(HF_WMODS[c->id].desc, out, cap) : -1;
  }
  return c->id < HF_WPN_COUNT ? copy_out(HF_WEAPONS[c->id].short_name, out, cap) : -1;
}

// The mod that the picker is asking about, by name and by what it does. The
// picker is the same screen whether a weapon or a mod is waiting, so it asks the
// same questions of a different table.
int hf_bridge_mod_name(int id, char *out, int cap) {
  if (id < 0 || id >= HF_WMOD_COUNT) return -1;
  return copy_out(HF_WMODS[id].name, out, cap);
}

int hf_bridge_mod_desc(int id, char *out, int cap) {
  if (id < 0 || id >= HF_WMOD_COUNT) return -1;
  return copy_out(HF_WMODS[id].desc, out, cap);
}

int hf_bridge_chest_state(hf_bridge *br, float *fo, int fcap, int32_t *io, int icap) {
  if (!br->running || !fo || !io) return 0;
  const hf_battle *b = &br->battle;
  const int need_i = HF_UI_CHEST_IHEADER + HF_UI_CHEST_MAX_ITEMS * HF_UI_CHEST_STRIDE;
  if (fcap < HF_UI_CHEST_FHEADER || icap < need_i) return 0;

  fo[0] = b->open_t;
  fo[1] = b->open_flash;

  io[0] = b->opening ? 1 : 0;
  io[1] = b->open_done ? 1 : 0;
  io[2] = b->open_choosing ? 1 : 0;
  io[3] = b->open_slot;
  io[4] = b->opening ? b->open_loot.n : 0;
  io[5] = b->open_loot.evolved ? 1 : 0;
  io[6] = (int32_t)b->open_loot.evolved_from;
  io[7] = (int32_t)b->open_loot.evolved_to;
  io[8] = (int32_t)b->open_loot.evolved_slot;
  io[9] = (int32_t)b->chests_opened;
  for (int i = 0; i < io[4] && i < HF_UI_CHEST_MAX_ITEMS; i++) {
    card_record(&b->open_loot.items[i], io + HF_UI_CHEST_IHEADER + i * HF_UI_CHEST_STRIDE);
  }
  return need_i;
}

int hf_bridge_chest_item_name(hf_bridge *br, int index, char *out, int cap) {
  if (!br->running || !br->battle.opening) return -1;
  if (index < 0 || index >= br->battle.open_loot.n) return -1;
  const hf_card *c = &br->battle.open_loot.items[index];
  if (c->kind == HF_CARD_PASSIVE) {
    return c->id < HF_PAS_COUNT ? copy_out(HF_PASSIVES[c->id].name, out, cap) : -1;
  }
  return c->id < HF_WPN_COUNT ? copy_out(HF_WEAPONS[c->id].name, out, cap) : -1;
}

void hf_bridge_chest_confirm(hf_bridge *br, int choice) {
  if (!br->running || !br->battle.opening) return;
  hf_battle_confirm_chest(&br->battle, choice);
}

// ── sound ────────────────────────────────────────────────────────────────────

int hf_bridge_sound_count(void) { return HF_SND_COUNT; }

int hf_bridge_sound_render(hf_bridge *br, int id, float *out, int frames) {
  (void)br;
  if (!out || frames <= 0 || id < 0 || id >= HF_SND_COUNT) return 0;
  // One sound at a time, from a silent mixer, so what comes back is that sound
  // and nothing else. The block is pulled in chunks because the mixer's own
  // render entry point caps a block at 4096 frames.
  // Capture is muted while rendering: building the bank plays every sound once,
  // and those would otherwise arrive at the host as a burst of events the
  // moment it started listening.
  //
  // The mixer is *not* re-initialised here. It was started by hf_bridge_start
  // and it stays up; an earlier version shut it down and brought it back for
  // every sound, which reloaded the whole sample bank sixty-six times and
  // crashed inside the loader. Rendering a sound is just playing it and
  // draining the pool, which the loop below already leaves empty.
  hf_snd_capture(false);
  hf_snd_play((hf_snd_id)id);

  int written = 0;
  while (written < frames) {
    const int want = frames - written < 2048 ? frames - written : 2048;
    const float peak = hf_snd_render_for_test(out + written * 2, want);
    written += want;
    // Nothing left in the pool: the sound has finished, and the rest of the
    // buffer stays silent rather than being filled with whatever comes next.
    if (peak <= 0.0f) break;
  }
  hf_snd_capture(true);
  return written;
}

int hf_bridge_sound_events(hf_bridge *br, float *out, int cap) {
  (void)br;
  if (!out || cap < HF_SND_EVENT_STRIDE) return 0;
  hf_snd_event ev[HF_SND_CAPTURE_MAX];
  const int n = hf_snd_capture_take(ev, HF_SND_CAPTURE_MAX);
  int written = 0;
  for (int i = 0; i < n && (i + 1) * HF_SND_EVENT_STRIDE <= cap; i++) {
    out[written++] = (float)ev[i].id;
    out[written++] = ev[i].x;
    out[written++] = ev[i].y;
    out[written++] = ev[i].gain;
    out[written++] = ev[i].positional ? 1.0f : 0.0f;
  }
  return written / HF_SND_EVENT_STRIDE;
}

// ── between runs ─────────────────────────────────────────────────────────────

static int copy_text(const char *src, char *out, int cap) {
  if (!out || cap <= 0) return -1;
  if (!src) {
    out[0] = '\0';
    return 0;
  }
  int n = 0;
  while (src[n] && n < cap - 1) {
    out[n] = src[n];
    n++;
  }
  out[n] = '\0';
  return n;
}

// The record is held here rather than reloaded per call. A hangar screen asks
// for the same numbers several times a frame, and reading a checksummed file
// that often to answer a question about a button is not a trade worth making.
static hf_meta *meta_of(hf_bridge *br) {
  if (!br->meta_loaded) {
    hf_meta_load(&br->meta);
    br->meta_loaded = true;
  }
  return &br->meta;
}

int hf_bridge_player_fixtures(hf_bridge *br, int32_t *out, int cap) {
  if (!out || !br->running) return 0;
  const hf_battle *b = &br->battle;
  const hf_ship_design *d = b->player.design;
  // A wreck has no plumes, no thrusters and no mounts. Without this the client
  // is handed the *last* state of her engines and her turret with no hull under
  // them, and — because the snapshot puts the player first and an enemy at the
  // head of the list once she is gone — draws them on that enemy instead. The
  // frame that caught it had a pirate wearing her turret.
  if (!d || b->player.destroyed) return 0;
  int n = 0;
  for (int i = 0; i < d->n_fixtures && (n + 1) * HF_UI_FIX_STRIDE <= cap; i++) {
    const int32_t *g = NULL;
    (void)g;
    int32_t *rec = out + n * HF_UI_FIX_STRIDE;
    rec[0] = (int32_t)d->fixtures[i].kind;
    rec[1] = 0;
    rec[2] = 0;
    rec[3] = 0;
    rec[4] = (int32_t)(d->fixtures[i].wx * 1000.0f);
    rec[5] = (int32_t)(d->fixtures[i].wy * 1000.0f);
    rec[6] = (int32_t)(d->fixtures[i].radius * 1000.0f);
    rec[7] = rec[8] = rec[9] = rec[10] = 0;
    n++;
  }
  // The guns come last and carry what a mount is doing: which way its barrels
  // are laid relative to the hull, and how hard they are working.
  const float nose = b->player.rot - 1.5707963f;
  for (int i = 0; i < b->n_weapons && (n + 1) * HF_UI_FIX_STRIDE <= cap; i++) {
    const hf_weapon *w = &b->weapons[i];
    if (w->hardpoint < 0 || w->hardpoint >= d->n_hardpoints) continue;
    const hf_module *m = &d->mods[d->hardpoints[w->hardpoint].mod];
    float laid = w->aim - nose;
    while (laid > 3.14159265f) laid -= 6.28318531f;
    while (laid < -3.14159265f) laid += 6.28318531f;
    int32_t *rec = out + n * HF_UI_FIX_STRIDE;
    rec[0] = 2; // a gun
    rec[1] = (int32_t)(laid * 1000.0f);
    rec[2] = (int32_t)(w->recoil * 1000.0f);
    rec[3] = (int32_t)(w->flash * 1000.0f);
    rec[4] = (int32_t)(m->wx * 1000.0f);
    rec[5] = (int32_t)(m->wy * 1000.0f);
    // The mount's own size, from the drawing: the turret's barbette is a
    // different object from a machine gun's nest and the client draws both. For
    // a gun it is how far the barrels reach from the pivot, which is where the
    // flash goes — the patch's pixels scaled into the world, and zero for a
    // mount with no art, which sends the flash back to a guess off the hull.
    rec[6] = (int32_t)((float)d->mount_reach[w->hardpoint] * d->world_per_px * 1000.0f);
    // And the art that turns with it: the handle of the patch cut out of the
    // hull, and the pivot inside the patch. The handle is claimed in the frame
    // below, so a client that asks for its pixels this frame gets them; a hull
    // whose patches were not cut reports a handle with nothing behind it, and
    // the client's sprite_meta says so and draws no patch — which is what the
    // ship looked like before any of this existed.
    const hf_hardpoint *hp = &d->hardpoints[w->hardpoint];
    const bool standing = hp->mod >= 0 && hp->mod < d->n_mods && b->player.alive[hp->mod];
    rec[7] = (d->mount_art[w->hardpoint] && standing) ? HF_SPRITE_PLAYER_BASE + 1 + (int32_t)w->hardpoint : 0;
    rec[8] = (int32_t)d->mount_pivot_x[w->hardpoint];
    rec[9] = (int32_t)d->mount_pivot_y[w->hardpoint];
    // How far the mount has come round from the way it was drawn. The nest is
    // the case that makes this a separate number: it faces aft-outward, so its
    // art at rest is not at zero and a client that turned every patch by the
    // laid bearing would swing both nests through the middle of the ship.
    float art = laid - hp->bearing;
    while (art > 3.14159265f) art -= 6.28318531f;
    while (art < -3.14159265f) art += 6.28318531f;
    rec[10] = (int32_t)(art * 1000.0f);
    n++;
  }
  return n;
}

int hf_bridge_player_guns(hf_bridge *br, int32_t *out, int cap) {
  if (!out || !br->running) return 0;
  const hf_battle *b = &br->battle;
  const hf_ship_design *d = b->player.design;
  int n = 0;
  for (int i = 0; i < b->n_weapons && (n + 1) * HF_UI_GUN_STRIDE <= cap; i++) {
    const hf_weapon *w = &b->weapons[i];
    const hf_weapon_def *def = &HF_WEAPONS[w->id];
    const bool declared = d && w->hardpoint >= 0 && w->hardpoint < d->n_hardpoints;
    const hf_hardpoint *hp = declared ? &d->hardpoints[w->hardpoint] : NULL;
    const float nose = b->player.rot - 1.5707963f;
    float laid = w->aim - nose;
    while (laid > 3.14159265f) laid -= 6.28318531f;
    while (laid < -3.14159265f) laid += 6.28318531f;
    int32_t *g = out + n * HF_UI_GUN_STRIDE;
    g[0] = (int32_t)w->id;
    g[1] = (int32_t)w->hardpoint;
    g[2] = hp ? (int32_t)hp->side : 0;
    g[3] = w->masked ? 1 : 0;
    g[4] = (int32_t)w->level;
    g[5] = (int32_t)((hp ? hp->bearing : 0.0f) * 1000.0f);
    g[6] = (int32_t)((hp ? hp->arc : def->arc) * 1000.0f);
    g[7] = (int32_t)(laid * 1000.0f);
    g[8] = (int32_t)(def->spread_rad * 1000.0f);
    n++;
  }
  return n;
}

int hf_bridge_meta_state(hf_bridge *br, int32_t *out, int cap) {
  if (!br->running || !out || cap < HF_UI_META_HEADER) return 0;
  const hf_meta *m = meta_of(br);
  hf_meta_bonus b;
  hf_meta_bonus_of(m, &b);

  const uint64_t scrap = m->scrap;
  out[0] = (int32_t)(scrap & 0x7FFFFFFF);
  out[1] = (int32_t)(scrap >> 31);
  out[2] = (int32_t)m->runs;
  out[3] = (int32_t)m->wins;
  out[4] = (int32_t)m->best_kills;
  out[5] = (int32_t)m->best_time_s;
  out[6] = (int32_t)m->selected_ship;
  out[7] = HF_META_TRACK_COUNT;
  out[8] = HF_PLAYER_SHIPS_N;
  for (int i = 0; i < HF_META_TRACK_COUNT; i++) out[9 + i] = (int32_t)m->tracks[i];
  out[15] = (int32_t)(b.module_mul * 1000.0f);
  out[16] = (int32_t)(b.shield_mul * 1000.0f);
  out[17] = (int32_t)(b.damage_mul * 1000.0f);
  out[18] = (int32_t)(b.speed_mul * 1000.0f);
  out[19] = (int32_t)(b.xp_mul * 1000.0f);
  return HF_UI_META_HEADER;
}

int hf_bridge_meta_track(hf_bridge *br, int index, int32_t *out, int cap) {
  if (!out || cap < HF_UI_TRACK_STRIDE) return 0;
  if (index < 0 || index >= HF_META_TRACK_COUNT) return 0;
  const hf_meta *m = meta_of(br);
  const hf_meta_def *d = &HF_META_TRACKS[index];
  const int level = m->tracks[index];
  const bool maxed = level >= d->max_level;
  const uint32_t cost = hf_meta_track_cost((hf_meta_track)index, level);

  out[0] = level;
  out[1] = d->max_level;
  out[2] = maxed ? -1 : (int32_t)cost;
  out[3] = (int32_t)(d->per_level * 1000.0f);
  // Whether it can be afforded right now, so the screen does not have to know
  // how scrap is stored or how a cost is computed.
  out[4] = (!maxed && m->scrap >= cost) ? 1 : 0;
  return HF_UI_TRACK_STRIDE;
}

int hf_bridge_meta_track_name(int index, char *out, int cap) {
  if (index < 0 || index >= HF_META_TRACK_COUNT) return -1;
  return copy_text(HF_META_TRACKS[index].name, out, cap);
}

int hf_bridge_meta_track_desc(int index, char *out, int cap) {
  if (index < 0 || index >= HF_META_TRACK_COUNT) return -1;
  return copy_text(HF_META_TRACKS[index].desc, out, cap);
}

int hf_bridge_meta_ship(hf_bridge *br, int index, int32_t *out, int cap) {
  if (!out || cap < HF_UI_SHIP_STRIDE) return 0;
  if (index < 0 || index >= HF_PLAYER_SHIPS_N) return 0;
  const hf_meta *m = meta_of(br);
  const hf_player_ship *sh = hf_player_ship_at(index);
  out[0] = hf_meta_ship_unlocked(m, index) ? 1 : 0;
  out[1] = (int32_t)sh->unlock_cost;
  out[2] = ((int)m->selected_ship == index) ? 1 : 0;
  out[3] = (int32_t)sh->faction;
  out[4] = (int32_t)sh->size;
  out[5] = sh->n_start;
  return HF_UI_SHIP_STRIDE;
}

int hf_bridge_meta_ship_name(int index, char *out, int cap) {
  if (index < 0 || index >= HF_PLAYER_SHIPS_N) return -1;
  return copy_text(hf_player_ship_at(index)->name, out, cap);
}

int hf_bridge_meta_ship_desc(int index, char *out, int cap) {
  if (index < 0 || index >= HF_PLAYER_SHIPS_N) return -1;
  return copy_text(hf_player_ship_at(index)->desc, out, cap);
}

int hf_bridge_meta_buy_track(hf_bridge *br, int index) {
  if (!br->running || index < 0 || index >= HF_META_TRACK_COUNT) return 0;
  hf_meta *m = meta_of(br);
  if (!hf_meta_buy_track(m, (hf_meta_track)index)) return 0;
  hf_meta_save(m);
  return 1;
}

int hf_bridge_meta_buy_ship(hf_bridge *br, int index) {
  if (!br->running || index < 0 || index >= HF_PLAYER_SHIPS_N) return 0;
  hf_meta *m = meta_of(br);
  if (!hf_meta_buy_ship(m, index)) return 0;
  hf_meta_save(m);
  return 1;
}

void hf_bridge_meta_select_ship(hf_bridge *br, int index) {
  if (!br->running || index < 0 || index >= HF_PLAYER_SHIPS_N) return;
  hf_meta *m = meta_of(br);
  if (!hf_meta_ship_unlocked(m, index)) return;
  m->selected_ship = (uint32_t)index;
  hf_meta_save(m);
}

void hf_bridge_meta_save(hf_bridge *br) {
  if (!br->running) return;
  hf_meta_save(meta_of(br));
}

int hf_bridge_bank_run(hf_bridge *br) {
  if (!br->running) return 0;
  hf_meta *m = meta_of(br);
  const uint64_t earned = hf_battle_bank_run(&br->battle, m);
  if (earned == 0) return 0;

  // The record is written here rather than through persist_meta: the bridge
  // keeps that flag off so a headless run cannot touch a player's file, and a
  // run the *player* finished is the one case that must write.
  if (!hf_meta_save(m)) {
    fprintf(stderr, "hulkfall: banked %llu salvage but the record would not write\n",
            (unsigned long long)earned);
  }
  return (int)earned;
}

// Ends a run the player left rather than one the ship lost, then banks it.
//
// Both halves matter and in this order: hf_battle_abandon_run gives the run the
// outcome the bank needs, and hf_bridge_bank_run then pays it and writes the
// record through the same path a death takes -- including the "banked %llu
// salvage but the record would not write" warning, which a leaving player needs
// to see just as much as a dying one.
int hf_bridge_abandon_run(hf_bridge *br) {
  if (!br->running) return 0;
  hf_battle_abandon_run(&br->battle);
  return hf_bridge_bank_run(br);
}

int hf_bridge_meta_selected_ship(hf_bridge *br) {
  return br->running ? (int)meta_of(br)->selected_ship : 0;
}
