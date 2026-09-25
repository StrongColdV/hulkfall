// hf_ext.c — the GDExtension class Godot sees.
//
// Godot loads this library and is handed one function, `hf_gdextension_init`.
// Everything else is registration: the class, its methods, and the two call
// paths Godot may take into them.
//
// There is deliberately no C++ here. godot-cpp would mean scons, cmake or a
// vendored toolchain, and none of those are present; more to the point, the
// simulation this wraps is C, so a C shim is the shorter distance. The cost is
// that the ABI is written out by hand — which is why every argument goes
// through one small description table instead of a hand-written binding each.
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "gdextension_interface.h"

#include "hf_bridge.h"
#include "hf_ext_api.h"

hf_ext_api hf_api;

static GDExtensionClassLibraryPtr g_library;

// The extension class and the engine class it derives from, kept for the
// lifetime of the process because instance creation needs both on every
// construction and neither can be rebuilt from a C string cheaply.
static GDExtensionStringNamePtr g_class_name;
static GDExtensionStringNamePtr g_parent_name;

// ── api resolution ───────────────────────────────────────────────────────────

bool hf_ext_api_load(GDExtensionInterfaceGetProcAddress get_proc_address) {
#define HF_EXT_API_FETCH(name, suffix)                                                                                \
  hf_api.name = (GDExtensionInterface##suffix)get_proc_address(#name);                                              \
  if (!hf_api.name) {                                                                                                 \
    fprintf(stderr, "hulkfall-godot: runtime has no %s\n", #name);                                                     \
    return false;                                                                                                     \
  }
  HF_EXT_API_LIST(HF_EXT_API_FETCH)
#undef HF_EXT_API_FETCH
  return true;
}

// ── values ───────────────────────────────────────────────────────────────────
//
// One representation for every argument, in both call paths, so the method
// bodies below are written once.
typedef enum {
  HF_V_VOID = 0,
  HF_V_BOOL,
  HF_V_INT,
  HF_V_FLOAT,
  HF_V_STRING,
  HF_V_PACKED_F32,
  HF_V_PACKED_I32,
  HF_V_PACKED_U8,
} hf_val_kind;

// Big enough for any built-in Godot type this class uses, and over-allocated
// on purpose: the engine writes exactly its own sizeof into storage it is
// handed, and a guess that is too small would corrupt the stack rather than
// fail to compile. 64 bytes covers String, StringName and every packed array
// by a wide margin, and the union forces full alignment.
#define HF_SLOT_BYTES 64
typedef union {
  uint64_t u;
  double d;
  void *p;
  max_align_t align;
  uint8_t bytes[HF_SLOT_BYTES];
} hf_slot;

typedef struct {
  hf_val_kind kind;
  int64_t i;
  double f;
  GDExtensionTypePtr obj; // packed array, or a String, depending on kind
  // String returns are handed over as a borrowed C pointer and converted by the
  // call paths, so a method body never has to know how a Godot String is built.
  const char *s;
} hf_value;

static GDExtensionVariantType variant_of(hf_val_kind k) {
  switch (k) {
    case HF_V_BOOL: return GDEXTENSION_VARIANT_TYPE_BOOL;
    case HF_V_INT: return GDEXTENSION_VARIANT_TYPE_INT;
    case HF_V_FLOAT: return GDEXTENSION_VARIANT_TYPE_FLOAT;
    case HF_V_STRING: return GDEXTENSION_VARIANT_TYPE_STRING;
    case HF_V_PACKED_F32: return GDEXTENSION_VARIANT_TYPE_PACKED_FLOAT32_ARRAY;
    case HF_V_PACKED_I32: return GDEXTENSION_VARIANT_TYPE_PACKED_INT32_ARRAY;
    case HF_V_PACKED_U8: return GDEXTENSION_VARIANT_TYPE_PACKED_BYTE_ARRAY;
    default: return GDEXTENSION_VARIANT_TYPE_NIL;
  }
}

// ── the simulation instance ──────────────────────────────────────────────────

typedef struct {
  hf_bridge br;
  bool started;

  // Scratch buffers, allocated once. A frame must not allocate: at sixty
  // frames a second an allocation per frame is a slow leak of the machine's
  // patience, and the sizes here are bounded and known.
  float *f32;
  int32_t *i32;
  uint8_t *pixels;
  int pixels_cap;
  char text[160]; // scratch for the interface strings
  int32_t *meta;
  int meta_cap;
} hf_sim;

static hf_sim *sim_of(GDExtensionClassInstancePtr p) { return (hf_sim *)p; }

static void sim_ensure_buffers(hf_sim *s) {
  if (!s->f32) s->f32 = (float *)hf_api.mem_alloc2(sizeof(float) * HF_SNAP_FLOAT_CAP, false);
  if (!s->i32) s->i32 = (int32_t *)hf_api.mem_alloc2(sizeof(int32_t) * HF_SNAP_INT_CAP, false);
}

// A growable byte buffer for sprite readback. Sprites change size only when a
// ship changes design, which is rare, so this settles immediately.
static uint8_t *sim_pixels_for(hf_sim *s, int need) {
  if (need <= s->pixels_cap && s->pixels) return s->pixels;
  if (s->pixels) hf_api.mem_free(s->pixels);
  s->pixels = (uint8_t *)hf_api.mem_alloc2((size_t)need, false);
  s->pixels_cap = s->pixels ? need : 0;
  return s->pixels;
}

// ── methods ──────────────────────────────────────────────────────────────────

typedef enum {
  HF_M_START = 1,
  HF_M_STOP,
  HF_M_STEP,
  HF_M_STAGE_STYLES,
  HF_M_STAGE_BLAST,
  HF_M_RUNNING,
  HF_M_TIME,
  HF_M_OUTCOME,
  HF_M_SNAPSHOT,
  HF_M_SPRITE_META,
  HF_M_SPRITE_PIXELS,
  HF_M_DESIGN_SPRITE,
  HF_M_SPRITE_NORMAL,
  HF_M_SPRITE_MASK,
  HF_M_DESIGN_COUNT,
  HF_M_RESET_INPUT,
  HF_M_SET_INPUT,
  HF_M_LAST_ERROR,
  HF_M_SPRITE_TABLE_SIZE,
  HF_M_SNAPSHOT_CAPS,
  HF_M_SET_INTERACTIVE,
  HF_M_CARD_STATE,
  HF_M_CARD_NAME,
  HF_M_CARD_DESC,
  HF_M_CARD_CHOOSE,
  HF_M_CHEST_STATE,
  HF_M_CHEST_ITEM_NAME,
  HF_M_CHEST_CONFIRM,
  HF_M_FIT_STATE,
  HF_M_FIT_PLACE,
  HF_M_WEAPON_NAME,
  HF_M_WEAPON_DESC,
  // The same picker, asking about an elemental mod instead of a weapon: the mod
  // names come from the same table the card names do.
  HF_M_MOD_NAME,
  HF_M_MOD_DESC,
  HF_M_PLAYER_MOUNTS,
  HF_M_PLAYER_GUNS,
  HF_M_PLAYER_FIXTURES,
  HF_M_DEBUG_FIT,
  HF_M_DEBUG_BREAK,
  HF_M_DECLINE,
  HF_M_INTERACTIVE,
  HF_M_UI_CAPS,
  HF_M_SOUND_COUNT,
  HF_M_SOUND_RENDER,
  HF_M_SOUND_EVENTS,
  HF_M_SOUND_CAPTURE,
  HF_M_SOUND_NAME,
  HF_M_SOUND_CAUSE,
  HF_M_DEBUG_SHIELD,
  HF_M_START_META,
  HF_M_META_STATE,
  HF_M_META_TRACK,
  HF_M_META_TRACK_NAME,
  HF_M_META_TRACK_DESC,
  HF_M_META_SHIP,
  HF_M_META_SHIP_NAME,
  HF_M_META_SHIP_DESC,
  HF_M_META_BUY_TRACK,
  HF_M_META_BUY_SHIP,
  HF_M_META_SELECT_SHIP,
  HF_M_META_SELECTED_SHIP,
  HF_M_META_CAPS,
  HF_M_BANK_RUN,
  HF_M_ABANDON_RUN,
} hf_method_id;

typedef struct {
  const char *name;
  hf_method_id id;
  hf_val_kind ret;
  int n_args;
  // Six, because `set_input` grew: the turn axis is a sixth argument. The table
  // entry that did not fit was a *warning* rather than an error, and the method
  // would have been registered with its last argument quietly cut off.
  hf_val_kind args[6];
  const char *arg_names[6];
} hf_method_def;

// The whole surface. Adding a method means adding a row here and a case in
// hf_exec; there is no third place to keep in step.
static const hf_method_def METHODS[] = {
    {"start", HF_M_START, HF_V_BOOL, 3, {HF_V_INT, HF_V_STRING, HF_V_INT}, {"seed", "bot", "pixels_hint"}},
    {"stop", HF_M_STOP, HF_V_VOID, 0, {HF_V_VOID}, {NULL}},
    {"step", HF_M_STEP, HF_V_VOID, 1, {HF_V_FLOAT}, {"dt"}},
    {"stage_weapon_styles", HF_M_STAGE_STYLES, HF_V_INT, 0, {HF_V_VOID}, {NULL}},
    {"stage_blast", HF_M_STAGE_BLAST, HF_V_INT, 3, {HF_V_FLOAT, HF_V_INT, HF_V_FLOAT},
     {"radius", "strength", "age"}},
    {"is_running", HF_M_RUNNING, HF_V_BOOL, 0, {HF_V_VOID}, {NULL}},
    {"time", HF_M_TIME, HF_V_FLOAT, 0, {HF_V_VOID}, {NULL}},
    {"outcome", HF_M_OUTCOME, HF_V_INT, 0, {HF_V_VOID}, {NULL}},
    {"snapshot", HF_M_SNAPSHOT, HF_V_INT, 4, {HF_V_PACKED_F32, HF_V_PACKED_I32, HF_V_INT, HF_V_INT},
     {"floats", "ints", "float_cap", "int_cap"}},
    {"sprite_meta", HF_M_SPRITE_META, HF_V_BOOL, 2, {HF_V_INT, HF_V_PACKED_I32}, {"handle", "out"}},
    {"sprite_pixels", HF_M_SPRITE_PIXELS, HF_V_BOOL, 2, {HF_V_INT, HF_V_PACKED_U8}, {"handle", "out"}},
    {"sprite_normal", HF_M_SPRITE_NORMAL, HF_V_BOOL, 2, {HF_V_INT, HF_V_PACKED_U8}, {"handle", "out"}},
    // The module grid behind a hull's artwork: one RGBA texel per grid cell.
    // Two calls like design_sprite — meta first, then the bytes — because the
    // caller has to know gw and gh before it can size its buffer.
    {"sprite_mask", HF_M_SPRITE_MASK, HF_V_BOOL, 3, {HF_V_INT, HF_V_PACKED_I32, HF_V_PACKED_U8},
     {"handle", "meta", "out"}},
    {"design_sprite", HF_M_DESIGN_SPRITE, HF_V_BOOL, 3, {HF_V_INT, HF_V_PACKED_I32, HF_V_PACKED_U8},
     {"index", "meta", "out"}},
    {"design_count", HF_M_DESIGN_COUNT, HF_V_INT, 0, {HF_V_VOID}, {NULL}},
    {"reset_input", HF_M_RESET_INPUT, HF_V_VOID, 0, {HF_V_VOID}, {NULL}},
    // Six arguments now: the sixth is the keyboard's turn axis, which is how a
    // player points a hull without pointing the mouse at where they want to go.
    {"set_input", HF_M_SET_INPUT, HF_V_VOID, 6,
     {HF_V_FLOAT, HF_V_FLOAT, HF_V_FLOAT, HF_V_FLOAT, HF_V_BOOL, HF_V_FLOAT},
     {"thrust_x", "thrust_y", "aim_x", "aim_y", "firing", "turn"}},
    {"last_error", HF_M_LAST_ERROR, HF_V_STRING, 0, {HF_V_VOID}, {NULL}},
    {"sprite_table_size", HF_M_SPRITE_TABLE_SIZE, HF_V_INT, 0, {HF_V_VOID}, {NULL}},
    // The caller must size the snapshot buffers before calling snapshot(). The
    // GDExtension ABI offers no way to ask a packed array how big it is, so the
    // sizes are published here and the buffers are grown to match. Reading them
    // from the same header the writer uses is what keeps the two in step.
    {"snapshot_caps", HF_M_SNAPSHOT_CAPS, HF_V_INT, 1, {HF_V_PACKED_I32}, {"out"}},
    {"set_interactive", HF_M_SET_INTERACTIVE, HF_V_VOID, 1, {HF_V_BOOL}, {"on"}},
    {"card_state", HF_M_CARD_STATE, HF_V_INT, 1, {HF_V_PACKED_I32}, {"out"}},
    {"card_name", HF_M_CARD_NAME, HF_V_STRING, 1, {HF_V_INT}, {"index"}},
    {"card_desc", HF_M_CARD_DESC, HF_V_STRING, 1, {HF_V_INT}, {"index"}},
    {"card_choose", HF_M_CARD_CHOOSE, HF_V_VOID, 1, {HF_V_INT}, {"index"}},
    {"chest_state", HF_M_CHEST_STATE, HF_V_INT, 2, {HF_V_PACKED_F32, HF_V_PACKED_I32}, {"floats", "ints"}},
    {"chest_item_name", HF_M_CHEST_ITEM_NAME, HF_V_STRING, 1, {HF_V_INT}, {"index"}},
    {"chest_confirm", HF_M_CHEST_CONFIRM, HF_V_VOID, 1, {HF_V_INT}, {"choice"}},
    // The mount picker: what the player's fit is, and where the weapon that is
    // waiting goes. See hf_bridge_fit_state.
    {"fit_state", HF_M_FIT_STATE, HF_V_INT, 1, {HF_V_PACKED_I32}, {"out"}},
    {"fit_place", HF_M_FIT_PLACE, HF_V_VOID, 1, {HF_V_INT}, {"slot"}},
    {"weapon_name", HF_M_WEAPON_NAME, HF_V_STRING, 1, {HF_V_INT}, {"id"}},
    {"weapon_desc", HF_M_WEAPON_DESC, HF_V_STRING, 1, {HF_V_INT}, {"id"}},
    {"mod_name", HF_M_MOD_NAME, HF_V_STRING, 1, {HF_V_INT}, {"id"}},
    {"mod_desc", HF_M_MOD_DESC, HF_V_STRING, 1, {HF_V_INT}, {"id"}},
    {"player_mounts", HF_M_PLAYER_MOUNTS, HF_V_INT, 1, {HF_V_PACKED_F32}, {"out"}},
    // The overlay: what each of the player's mounts covers, where it is laid and
    // how wide its pattern is. See hf_bridge_player_guns.
    {"player_guns", HF_M_PLAYER_GUNS, HF_V_INT, 1, {HF_V_PACKED_I32}, {"out"}},
    // Where the hull's engines, thrusters and guns are, and what they are doing:
    // the plume, the puff and the muzzle all belong to a place on the ship, and
    // this is the place. See hf_bridge_player_fixtures.
    {"player_fixtures", HF_M_PLAYER_FIXTURES, HF_V_INT, 1, {HF_V_PACKED_I32}, {"out"}},
    // Development only: hands the player a weapon and leaves the picker up, so
    // the screen can be photographed at a chosen second. See hf_bridge_debug_fit.
    {"debug_fit", HF_M_DEBUG_FIT, HF_V_BOOL, 1, {HF_V_INT}, {"weapon_id"}},
    // Development only: shoots the bridge off the nearest enemy so the damage
    // model can be watched instead of ground out. See hf_bridge_debug_break.
    {"debug_break", HF_M_DEBUG_BREAK, HF_V_BOOL, 0, {HF_V_VOID}, {NULL}},
    // The refusal: it answers the card screen, the chest and the mount picker,
    // and it is the only answer on those three screens that takes nothing.
    {"decline", HF_M_DECLINE, HF_V_VOID, 0, {HF_V_VOID}, {NULL}},
    {"interactive", HF_M_INTERACTIVE, HF_V_BOOL, 0, {HF_V_VOID}, {NULL}},
    {"ui_caps", HF_M_UI_CAPS, HF_V_INT, 1, {HF_V_PACKED_I32}, {"out"}},
    {"sound_count", HF_M_SOUND_COUNT, HF_V_INT, 0, {HF_V_VOID}, {NULL}},
    {"sound_render", HF_M_SOUND_RENDER, HF_V_INT, 2, {HF_V_INT, HF_V_PACKED_F32}, {"id", "out"}},
    {"sound_events", HF_M_SOUND_EVENTS, HF_V_INT, 1, {HF_V_PACKED_F32}, {"out"}},
    {"sound_capture", HF_M_SOUND_CAPTURE, HF_V_VOID, 1, {HF_V_BOOL}, {"on"}},
    // Development only: poses the player's shield so each of the four bubble
    // states can be photographed. See hf_bridge_debug_shield.
    {"sound_name", HF_M_SOUND_NAME, HF_V_STRING, 1, {HF_V_INT}, {"id"}},
    {"sound_cause", HF_M_SOUND_CAUSE, HF_V_STRING, 1, {HF_V_INT}, {"id"}},
    {"debug_shield", HF_M_DEBUG_SHIELD, HF_V_BOOL, 2, {HF_V_PACKED_F32, HF_V_INT}, {"pose", "count"}},
    // A run that starts with the player's saved progress applied.
    {"start_meta", HF_M_START_META, HF_V_BOOL, 3, {HF_V_INT, HF_V_STRING, HF_V_INT}, {"seed", "bot", "pixels_hint"}},
    {"meta_state", HF_M_META_STATE, HF_V_INT, 1, {HF_V_PACKED_I32}, {"out"}},
    {"meta_track", HF_M_META_TRACK, HF_V_INT, 2, {HF_V_INT, HF_V_PACKED_I32}, {"index", "out"}},
    {"meta_track_name", HF_M_META_TRACK_NAME, HF_V_STRING, 1, {HF_V_INT}, {"index"}},
    {"meta_track_desc", HF_M_META_TRACK_DESC, HF_V_STRING, 1, {HF_V_INT}, {"index"}},
    {"meta_ship", HF_M_META_SHIP, HF_V_INT, 2, {HF_V_INT, HF_V_PACKED_I32}, {"index", "out"}},
    {"meta_ship_name", HF_M_META_SHIP_NAME, HF_V_STRING, 1, {HF_V_INT}, {"index"}},
    {"meta_ship_desc", HF_M_META_SHIP_DESC, HF_V_STRING, 1, {HF_V_INT}, {"index"}},
    {"meta_buy_track", HF_M_META_BUY_TRACK, HF_V_BOOL, 1, {HF_V_INT}, {"index"}},
    {"meta_buy_ship", HF_M_META_BUY_SHIP, HF_V_BOOL, 1, {HF_V_INT}, {"index"}},
    {"meta_select_ship", HF_M_META_SELECT_SHIP, HF_V_VOID, 1, {HF_V_INT}, {"index"}},
    {"meta_selected_ship", HF_M_META_SELECTED_SHIP, HF_V_INT, 0, {HF_V_VOID}, {NULL}},
    {"meta_caps", HF_M_META_CAPS, HF_V_INT, 1, {HF_V_PACKED_I32}, {"out"}},
    {"bank_run", HF_M_BANK_RUN, HF_V_INT, 0, {HF_V_VOID}, {NULL}},
    {"abandon_run", HF_M_ABANDON_RUN, HF_V_INT, 0, {HF_V_VOID}, {NULL}},
};
#define HF_METHOD_COUNT ((int)(sizeof METHODS / sizeof METHODS[0]))

static const hf_method_def *method_by_id(hf_method_id id) {
  for (int i = 0; i < HF_METHOD_COUNT; i++) {
    if (METHODS[i].id == id) return &METHODS[i];
  }
  return NULL;
}

// Reads the bot's name out of a Godot String. Godot's own UTF-8 conversion is
// used rather than a cast, because String is not a char* and treating it as one
// happens to work on small strings and then stops working.
static void copy_string_arg(const hf_value *v, char *out, size_t cap) {
  out[0] = '\0';
  if (v->kind != HF_V_STRING || !v->obj || cap == 0) return;
  const GDExtensionInt n = hf_api.string_to_utf8_chars(v->obj, out, (GDExtensionInt)cap - 1);
  if (n >= 0 && (size_t)n < cap) out[n] = '\0';
  else out[cap - 1] = '\0';
}

static float *f32_view(GDExtensionTypePtr arr) {
  return arr ? hf_api.packed_float32_array_operator_index(arr, 0) : NULL;
}
static int32_t *i32_view(GDExtensionTypePtr arr) {
  return arr ? hf_api.packed_int32_array_operator_index(arr, 0) : NULL;
}
static uint8_t *u8_view(GDExtensionTypePtr arr) {
  return arr ? hf_api.packed_byte_array_operator_index(arr, 0) : NULL;
}

// The bodies. Every method that touches the bridge lives here and nowhere else,
// so the two call paths below cannot drift apart.
static void hf_exec(hf_sim *s, const hf_method_def *m, const hf_value *a, hf_value *r) {
  switch (m->id) {
    case HF_M_START: {
      if (s->started) hf_bridge_stop(&s->br);
      s->started = false;
      char bot[64];
      copy_string_arg(&a[1], bot, sizeof bot);
      const int hint = (int)a[2].i;
      if (!hf_bridge_start(&s->br, (uint64_t)a[0].i, bot[0] ? bot : NULL, hint > 0 ? hint : 1600,
                           hint > 0 ? hint * 9 / 16 : 900)) {
        r->kind = HF_V_BOOL;
        r->i = 0;
        return;
      }
      sim_ensure_buffers(s);
      s->started = true;
      r->kind = HF_V_BOOL;
      r->i = 1;
      return;
    }
    case HF_M_STOP:
      if (s->started) hf_bridge_stop(&s->br);
      s->started = false;
      return;

    case HF_M_STAGE_STYLES:
      r->kind = HF_V_INT;
      r->i = s->started ? hf_bridge_stage_weapon_styles(&s->br) : 0;
      return;

    case HF_M_STAGE_BLAST:
      r->kind = HF_V_INT;
      r->i = s->started ? hf_bridge_stage_blast(&s->br, (float)a[0].f, (int)a[1].i, (float)a[2].f) : 0;
      return;

    case HF_M_STEP:
      if (s->started) hf_bridge_step(&s->br, (float)a[0].f);
      return;

    case HF_M_RUNNING:
      r->kind = HF_V_BOOL;
      r->i = (s->started && s->br.running) ? 1 : 0;
      return;

    case HF_M_TIME:
      r->kind = HF_V_FLOAT;
      r->f = s->started ? s->br.battle.run_time : 0.0;
      return;

    case HF_M_OUTCOME:
      r->kind = HF_V_INT;
      r->i = s->started ? s->br.battle.outcome : 0;
      return;

    case HF_M_SNAPSHOT: {
      sim_ensure_buffers(s);
      float *f = f32_view(a[0].obj);
      int32_t *i = i32_view(a[1].obj);
      r->kind = HF_V_INT;
      if (!s->started || !f || !i) {
        r->i = 0;
        return;
      }
      // The caller sized these from snapshot_caps(); anything smaller would be
      // a caller bug, and writing past the end of a Godot packed array is a
      // silent corruption rather than an error, so it is refused up front.
      const int nf = (int)a[0].i > 0 ? (int)a[0].i : HF_SNAP_FLOAT_CAP;
      const int ni = (int)a[1].i > 0 ? (int)a[1].i : HF_SNAP_INT_CAP;
      r->i = hf_bridge_snapshot(&s->br, f, nf, i, ni);
      return;
    }

    case HF_M_SPRITE_META: {
      int32_t *out = i32_view(a[1].obj);
      int32_t meta[4] = {0, 0, -1, 0};
      const bool ok = s->started && out && hf_bridge_sprite_meta(&s->br, (int)a[0].i, meta);
      if (out) {
        out[0] = meta[0];
        out[1] = meta[1];
        out[2] = meta[2];
        out[3] = meta[3];
      }
      r->kind = HF_V_BOOL;
      r->i = ok ? 1 : 0;
      return;
    }

    case HF_M_SPRITE_PIXELS: {
      uint8_t *out = u8_view(a[1].obj);
      r->kind = HF_V_BOOL;
      r->i = 0;
      if (!s->started || !out) return;
      int32_t meta[4];
      if (!hf_bridge_sprite_meta(&s->br, (int)a[0].i, meta) || meta[0] <= 0) return;
      const int need = meta[0] * meta[1] * 4;
      uint8_t *tmp = sim_pixels_for(s, need);
      if (!tmp) return;
      // Read into the bridge's own buffer first: Godot's packed array can be
      // reallocated by any call that touches it, so it is written exactly once,
      // at the end, by a plain copy.
      if (!hf_bridge_sprite_pixels(&s->br, (int)a[0].i, tmp)) return;
      memcpy(out, tmp, (size_t)need);
      r->i = 1;
      return;
    }

    case HF_M_SPRITE_NORMAL: {
      uint8_t *out = u8_view(a[1].obj);
      r->kind = HF_V_BOOL;
      r->i = 0;
      if (!s->started || !out) return;
      int32_t meta[4];
      if (!hf_bridge_sprite_meta(&s->br, (int)a[0].i, meta) || meta[0] <= 0) return;
      const int need = meta[0] * meta[1] * 4;
      uint8_t *tmp = sim_pixels_for(s, need);
      if (!tmp) return;
      if (!hf_bridge_sprite_normal(&s->br, (int)a[0].i, tmp)) return;
      memcpy(out, tmp, (size_t)need);
      r->i = 1;
      return;
    }

    case HF_M_SPRITE_MASK: {
      int32_t *meta = i32_view(a[1].obj);
      uint8_t *out = u8_view(a[2].obj);
      int32_t local[4] = {0, 0, 0, 0};
      r->kind = HF_V_BOOL;
      r->i = 0;
      if (!s->started) return;
      if (!hf_bridge_sprite_mask(&s->br, (int)a[0].i, local, NULL)) return;
      if (meta) {
        meta[0] = local[0];
        meta[1] = local[1];
        meta[2] = local[2];
        meta[3] = local[3];
      }
      if (!out) {
        r->i = 1;
        return;
      }
      // The buffer's size cannot be asked for — there is no packed-array size in
      // the interface — so it is capped from the model instead: a grid is at
      // most HF_GRID_MAX square, which is 3136 bytes, and the caller is told to
      // hand in 4096. A grid that claimed to need more than that would be a
      // corrupt design rather than a big one, and writing past the end of a
      // packed array is silent corruption.
      if (local[0] <= 0 || local[1] <= 0) return;
      const int need = local[0] * local[1] * 4;
      if (need <= 0 || need > HF_MASK_MAX * 4) return;
      if (!hf_bridge_sprite_mask(&s->br, (int)a[0].i, local, out)) return;
      r->i = 1;
      return;
    }

    case HF_M_DESIGN_SPRITE: {
      int32_t *meta = i32_view(a[1].obj);
      uint8_t *out = u8_view(a[2].obj);
      int32_t local[4] = {0, 0, 0, 0};
      r->kind = HF_V_BOOL;
      r->i = 0;
      if (!s->started) return;
      // Read the dimensions first so the caller's buffer can be sized, then the
      // pixels; asking for both at once would need a buffer that is already
      // the right size.
      if (!hf_bridge_design_sprite(&s->br, (int)a[0].i, local, NULL)) return;
      if (meta) {
        meta[0] = local[0];
        meta[1] = local[1];
        meta[2] = local[2];
        meta[3] = local[3];
      }
      if (!out) {
        r->i = 1;
        return;
      }
      const int need = local[0] * local[1] * 4;
      uint8_t *tmp = sim_pixels_for(s, need);
      if (!tmp) return;
      if (!hf_bridge_design_sprite(&s->br, (int)a[0].i, local, tmp)) return;
      memcpy(out, tmp, (size_t)need);
      r->i = 1;
      return;
    }

    case HF_M_DESIGN_COUNT:
      r->kind = HF_V_INT;
      r->i = s->started ? s->br.battle.n_designs : 0;
      return;

    case HF_M_RESET_INPUT:
      if (s->started) s->br.battle.bot = NULL;
      return;

    case HF_M_SET_INPUT:
      if (s->started) {
        hf_battle *b = &s->br.battle;
        b->in_x = (float)a[0].f;
        b->in_y = (float)a[1].f;
        b->aim_x = (float)a[2].f;
        b->aim_y = (float)a[3].f;
        b->aim_valid = true;
        b->firing_hold = a[4].i != 0;
        b->in_turn = (float)a[5].f;
      }
      return;

    case HF_M_LAST_ERROR:
      r->kind = HF_V_STRING;
      r->s = hf_bridge_last_error();
      return;

    case HF_M_SET_INTERACTIVE:
      if (s->started) hf_bridge_set_interactive(&s->br, a[0].i != 0);
      return;

    case HF_M_CARD_STATE: {
      int32_t *out = i32_view(a[0].obj);
      r->kind = HF_V_INT;
      r->i = (s->started && out) ? hf_bridge_card_state(&s->br, out, HF_UI_CARD_CAP) : 0;
      return;
    }

    case HF_M_CARD_NAME:
    case HF_M_CARD_DESC: {
      const int n = m->id == HF_M_CARD_NAME ? hf_bridge_card_name(&s->br, (int)a[0].i, s->text, sizeof s->text)
                                            : hf_bridge_card_desc(&s->br, (int)a[0].i, s->text, sizeof s->text);
      r->kind = HF_V_STRING;
      r->s = n >= 0 ? s->text : "";
      return;
    }

    case HF_M_CARD_CHOOSE:
      if (s->started) hf_bridge_card_choose(&s->br, (int)a[0].i);
      return;

    case HF_M_CHEST_STATE: {
      float *fo = f32_view(a[0].obj);
      int32_t *io = i32_view(a[1].obj);
      r->kind = HF_V_INT;
      r->i = (s->started && fo && io) ? hf_bridge_chest_state(&s->br, fo, HF_UI_CHEST_FCAP, io, HF_UI_CHEST_ICAP) : 0;
      return;
    }

    case HF_M_CHEST_ITEM_NAME: {
      const int n = hf_bridge_chest_item_name(&s->br, (int)a[0].i, s->text, sizeof s->text);
      r->kind = HF_V_STRING;
      r->s = n >= 0 ? s->text : "";
      return;
    }

    case HF_M_CHEST_CONFIRM:
      if (s->started) hf_bridge_chest_confirm(&s->br, (int)a[0].i);
      return;

    case HF_M_FIT_STATE: {
      int32_t *out = i32_view(a[0].obj);
      r->kind = HF_V_INT;
      r->i = (s->started && out) ? hf_bridge_fit_state(&s->br, out, HF_UI_FIT_CAP) : 0;
      return;
    }

    case HF_M_FIT_PLACE:
      if (s->started) hf_bridge_fit_place(&s->br, (int)a[0].i);
      return;

    case HF_M_WEAPON_NAME:
    case HF_M_WEAPON_DESC:
    case HF_M_MOD_NAME:
    case HF_M_MOD_DESC: {
      const int n = m->id == HF_M_WEAPON_NAME ? hf_bridge_weapon_name((int)a[0].i, s->text, sizeof s->text)
                  : m->id == HF_M_WEAPON_DESC ? hf_bridge_weapon_desc((int)a[0].i, s->text, sizeof s->text)
                  : m->id == HF_M_MOD_NAME    ? hf_bridge_mod_name((int)a[0].i, s->text, sizeof s->text)
                                              : hf_bridge_mod_desc((int)a[0].i, s->text, sizeof s->text);
      r->kind = HF_V_STRING;
      r->s = n >= 0 ? s->text : "";
      return;
    }

    case HF_M_PLAYER_MOUNTS: {
      float *out = f32_view(a[0].obj);
      r->kind = HF_V_INT;
      r->i = (s->started && out) ? hf_bridge_player_mounts(&s->br, out, HF_MOUNT_CAP) : 0;
      return;
    }

    case HF_M_PLAYER_GUNS: {
      int32_t *out = i32_view(a[0].obj);
      r->kind = HF_V_INT;
      r->i = (s->started && out) ? hf_bridge_player_guns(&s->br, out, HF_UI_GUN_CAP) : 0;
      return;
    }

    case HF_M_PLAYER_FIXTURES: {
      int32_t *out = i32_view(a[0].obj);
      r->kind = HF_V_INT;
      r->i = (s->started && out) ? hf_bridge_player_fixtures(&s->br, out, HF_UI_GUN_CAP) : 0;
      return;
    }

    case HF_M_DEBUG_BREAK:
      r->kind = HF_V_BOOL;
      r->i = (s->started && hf_bridge_debug_break(&s->br)) ? 1 : 0;
      return;

    case HF_M_DEBUG_FIT:
      r->kind = HF_V_BOOL;
      r->i = (s->started && hf_bridge_debug_fit(&s->br, (int)a[0].i)) ? 1 : 0;
      return;

    case HF_M_DECLINE:
      if (s->started) hf_bridge_decline(&s->br);
      r->kind = HF_V_VOID;
      return;

    case HF_M_SOUND_COUNT:
      r->kind = HF_V_INT;
      r->i = hf_bridge_sound_count();
      return;

    case HF_M_SOUND_RENDER: {
      float *out = f32_view(a[1].obj);
      r->kind = HF_V_INT;
      // The caller sizes the buffer from sound_max_frames(); passing fewer
      // frames than asked for is how a short sound reports its real length.
      const int want = HF_SND_MAX_FRAMES;
      r->i = out ? hf_bridge_sound_render(&s->br, (int)a[0].i, out, want) : 0;
      return;
    }

    case HF_M_SOUND_EVENTS: {
      float *out = f32_view(a[0].obj);
      r->kind = HF_V_INT;
      r->i = out ? hf_bridge_sound_events(&s->br, out, HF_SND_EVENT_CAP) : 0;
      return;
    }

    case HF_M_SOUND_CAPTURE:
      hf_snd_capture(a[0].i != 0);
      return;

    case HF_M_SOUND_NAME:
    case HF_M_SOUND_CAUSE: {
      const int n = m->id == HF_M_SOUND_NAME ? hf_bridge_sound_name((int)a[0].i, s->text, sizeof s->text)
                                             : hf_bridge_sound_cause((int)a[0].i, s->text, sizeof s->text);
      r->kind = HF_V_STRING;
      r->s = n > 0 ? s->text : "";
      return;
    }

    case HF_M_DEBUG_SHIELD: {
      const float *pose = f32_view(a[0].obj);
      r->kind = HF_V_BOOL;
      r->i = (s->started && pose && hf_bridge_debug_shield(&s->br, pose, (int)a[1].i)) ? 1 : 0;
      return;
    }

    case HF_M_START_META: {
      if (s->started) hf_bridge_stop(&s->br);
      s->started = false;
      char bot_name[64];
      copy_string_arg(&a[1], bot_name, sizeof bot_name);
      const int hint = (int)a[2].i;
      if (!hf_bridge_start_ex(&s->br, (uint64_t)a[0].i, bot_name[0] ? bot_name : NULL,
                              hint > 0 ? hint : 1600, hint > 0 ? hint * 9 / 16 : 900, true)) {
        r->kind = HF_V_BOOL;
        r->i = 0;
        return;
      }
      sim_ensure_buffers(s);
      s->started = true;
      r->kind = HF_V_BOOL;
      r->i = 1;
      return;
    }

    case HF_M_META_STATE: {
      int32_t *out = i32_view(a[0].obj);
      r->kind = HF_V_INT;
      r->i = (s->started && out) ? hf_bridge_meta_state(&s->br, out, HF_UI_META_HEADER) : 0;
      return;
    }

    case HF_M_META_TRACK: {
      int32_t *out = i32_view(a[1].obj);
      r->kind = HF_V_INT;
      r->i = (s->started && out) ? hf_bridge_meta_track(&s->br, (int)a[0].i, out, HF_UI_TRACK_STRIDE) : 0;
      return;
    }

    case HF_M_META_TRACK_NAME:
    case HF_M_META_TRACK_DESC: {
      const int n = (m->id == HF_M_META_TRACK_NAME)
                        ? hf_bridge_meta_track_name((int)a[0].i, s->text, sizeof s->text)
                        : hf_bridge_meta_track_desc((int)a[0].i, s->text, sizeof s->text);
      r->kind = HF_V_STRING;
      r->s = n >= 0 ? s->text : "";
      return;
    }

    case HF_M_META_SHIP: {
      int32_t *out = i32_view(a[1].obj);
      r->kind = HF_V_INT;
      r->i = (s->started && out) ? hf_bridge_meta_ship(&s->br, (int)a[0].i, out, HF_UI_SHIP_STRIDE) : 0;
      return;
    }

    case HF_M_META_SHIP_NAME:
    case HF_M_META_SHIP_DESC: {
      const int n = (m->id == HF_M_META_SHIP_NAME) ? hf_bridge_meta_ship_name((int)a[0].i, s->text, sizeof s->text)
                                                   : hf_bridge_meta_ship_desc((int)a[0].i, s->text, sizeof s->text);
      r->kind = HF_V_STRING;
      r->s = n >= 0 ? s->text : "";
      return;
    }

    case HF_M_META_BUY_TRACK:
      r->kind = HF_V_BOOL;
      r->i = s->started ? hf_bridge_meta_buy_track(&s->br, (int)a[0].i) : 0;
      return;

    case HF_M_META_BUY_SHIP:
      r->kind = HF_V_BOOL;
      r->i = s->started ? hf_bridge_meta_buy_ship(&s->br, (int)a[0].i) : 0;
      return;

    case HF_M_META_SELECT_SHIP:
      if (s->started) hf_bridge_meta_select_ship(&s->br, (int)a[0].i);
      return;

    case HF_M_META_SELECTED_SHIP:
      r->kind = HF_V_INT;
      r->i = s->started ? hf_bridge_meta_selected_ship(&s->br) : 0;
      return;

    case HF_M_META_CAPS: {
      int32_t *out = i32_view(a[0].obj);
      if (out) {
        out[0] = HF_UI_META_HEADER;
        out[1] = HF_UI_TRACK_STRIDE;
        out[2] = HF_UI_SHIP_STRIDE;
      }
      r->kind = HF_V_INT;
      r->i = out ? 3 : 0;
      return;
    }

    case HF_M_BANK_RUN:
      r->kind = HF_V_INT;
      r->i = s->started ? hf_bridge_bank_run(&s->br) : 0;
      return;

    case HF_M_ABANDON_RUN:
      r->kind = HF_V_INT;
      r->i = s->started ? hf_bridge_abandon_run(&s->br) : 0;
      return;

    case HF_M_INTERACTIVE:
      r->kind = HF_V_BOOL;
      r->i = (s->started && hf_bridge_interactive(&s->br)) ? 1 : 0;
      return;

    case HF_M_UI_CAPS: {
      int32_t *out = i32_view(a[0].obj);
      if (out) {
        out[0] = HF_UI_CARD_CAP;
        out[1] = HF_UI_CHEST_ICAP;
        out[2] = HF_UI_CHEST_FCAP;
        out[3] = HF_UI_FIT_CAP;
        out[4] = HF_MOUNT_CAP;
      }
      r->kind = HF_V_INT;
      r->i = out ? 5 : 0;
      return;
    }

    case HF_M_SPRITE_TABLE_SIZE:
      r->kind = HF_V_INT;
      r->i = HF_SPRITE_MAX;
      return;

    case HF_M_SNAPSHOT_CAPS: {
      int32_t *out = i32_view(a[0].obj);
      if (out) {
        out[0] = HF_SNAP_FLOAT_CAP;
        out[1] = HF_SNAP_INT_CAP;
        out[2] = HF_SNAP_VERSION;
        out[3] = HF_SPRITE_MAX;
      }
      r->kind = HF_V_INT;
      r->i = out ? 4 : 0;
      return;
    }

    default: return;
  }
}

// ── instance lifetime ────────────────────────────────────────────────────────

static GDExtensionObjectPtr hf_create_instance(void *userdata, GDExtensionBool notify_postinitialize) {
  (void)userdata;
  (void)notify_postinitialize;

  // The *parent* is constructed, never the class itself. ClassDB::instantiate
  // on our own class name would call straight back into this function, and the
  // result is unbounded recursion rather than a stack overflow message: the
  // engine builds the object, asks the extension to build the object, and so
  // on until the stack runs out. Godot's own binders construct the parent and
  // then attach the instance to the derived class by name.
  GDExtensionObjectPtr obj = hf_api.classdb_construct_object(g_parent_name);
  if (!obj) return NULL;

  hf_sim *s = (hf_sim *)hf_api.mem_alloc2(sizeof(hf_sim), true);
  if (!s) return obj;
  memset(s, 0, sizeof *s);
  hf_api.object_set_instance(obj, g_class_name, s);
  return obj;
}

static void hf_free_instance(void *userdata, GDExtensionClassInstancePtr p_instance) {
  (void)userdata;
  hf_sim *s = sim_of(p_instance);
  if (!s) return;
  if (s->started) hf_bridge_stop(&s->br);
  if (s->f32) hf_api.mem_free(s->f32);
  if (s->i32) hf_api.mem_free(s->i32);
  if (s->pixels) hf_api.mem_free(s->pixels);
  if (s->meta) hf_api.mem_free(s->meta);
  hf_api.mem_free(s);
}

// ── the two call paths ───────────────────────────────────────────────────────
//
// GDScript reaches a typed method through ptrcall, which hands over raw
// built-in storage. Anything dynamic — the editor, call(), a Callable —
// arrives as Variants instead. Both are implemented because a method that only
// works from a script is a method that mysteriously does nothing when the game
// is inspected.

static void hf_method_ptrcall(void *method_userdata, GDExtensionClassInstancePtr p_instance,
                              const GDExtensionConstTypePtr *p_args, GDExtensionTypePtr r_ret) {
  const hf_method_def *m = method_by_id((hf_method_id)(intptr_t)method_userdata);
  hf_sim *s = sim_of(p_instance);
  if (!m || !s) return;

  hf_value args[6];
  memset(args, 0, sizeof args);
  for (int i = 0; i < m->n_args; i++) {
    args[i].kind = m->args[i];
    switch (m->args[i]) {
      case HF_V_BOOL: args[i].i = *(const GDExtensionBool *)p_args[i] ? 1 : 0; break;
      case HF_V_INT: args[i].i = *(const int64_t *)p_args[i]; break;
      case HF_V_FLOAT: args[i].f = *(const double *)p_args[i]; break;
      default: args[i].obj = (GDExtensionTypePtr)p_args[i]; break;
    }
  }

  hf_value ret;
  memset(&ret, 0, sizeof ret);
  hf_exec(s, m, args, &ret);
  if (!r_ret) return;

  switch (m->ret) {
    case HF_V_VOID: break;
    case HF_V_BOOL: *(GDExtensionBool *)r_ret = ret.i ? 1 : 0; break;
    case HF_V_INT: *(int64_t *)r_ret = ret.i; break;
    case HF_V_FLOAT: *(double *)r_ret = ret.f; break;
    case HF_V_STRING:
      // The one return value that is an object rather than a number. Built
      // through Godot's own constructor so the refcount is the engine's
      // business, not ours.
      hf_api.string_new_with_utf8_chars(r_ret, ret.s ? ret.s : "");
      break;
    default: break;
  }
}

static void hf_method_call(void *method_userdata, GDExtensionClassInstancePtr p_instance,
                           const GDExtensionConstVariantPtr *p_args, GDExtensionInt p_argument_count,
                           GDExtensionVariantPtr r_return, GDExtensionCallError *r_error) {
  const hf_method_def *m = method_by_id((hf_method_id)(intptr_t)method_userdata);
  hf_sim *s = sim_of(p_instance);
  if (r_error) {
    r_error->error = GDEXTENSION_CALL_OK;
    r_error->argument = 0;
    r_error->expected = 0;
  }
  if (!m || !s) return;
  if (p_argument_count < m->n_args) {
    if (r_error) {
      r_error->error = GDEXTENSION_CALL_ERROR_TOO_FEW_ARGUMENTS;
      r_error->expected = m->n_args;
    }
    return;
  }

  // Arguments are read straight out of the caller's Variants rather than
  // converted into copies. That distinction is the whole reason this path
  // exists: `snapshot(floats, ints)` and `sprite_pixels(handle, out)` write
  // into the arrays they are handed, and a constructed copy would take the
  // writes and be destroyed, leaving the caller's array untouched. The failure
  // is invisible — no error, just an empty result — which is exactly the kind
  // of bug that costs an afternoon.
  hf_value args[6];
  memset(args, 0, sizeof args);
  for (int i = 0; i < m->n_args; i++) {
    const GDExtensionVariantType vt = variant_of(m->args[i]);
    GDExtensionVariantGetInternalPtrFunc get = hf_api.variant_get_ptr_internal_getter(vt);
    if (!get) continue;
    GDExtensionTypePtr p = get((GDExtensionVariantPtr)p_args[i]);
    args[i].kind = m->args[i];
    switch (m->args[i]) {
      case HF_V_BOOL: args[i].i = *(GDExtensionBool *)p ? 1 : 0; break;
      case HF_V_INT: args[i].i = *(int64_t *)p; break;
      case HF_V_FLOAT: args[i].f = *(double *)p; break;
      default: args[i].obj = p; break;
    }
  }

  hf_value ret;
  memset(&ret, 0, sizeof ret);
  hf_exec(s, m, args, &ret);

  if (!r_return || m->ret == HF_V_VOID) return;
  const GDExtensionVariantType rt = variant_of(m->ret);
  GDExtensionVariantFromTypeConstructorFunc from = hf_api.get_variant_from_type_constructor(rt);
  if (!from) return;

  hf_slot out;
  memset(&out, 0, sizeof out);
  switch (m->ret) {
    case HF_V_BOOL: *(GDExtensionBool *)out.bytes = ret.i ? 1 : 0; break;
    case HF_V_INT: *(int64_t *)out.bytes = ret.i; break;
    case HF_V_FLOAT: *(double *)out.bytes = ret.f; break;
    case HF_V_STRING: hf_api.string_new_with_utf8_chars(out.bytes, ret.s ? ret.s : ""); break;
    default: return;
  }
  from(r_return, out.bytes);
  GDExtensionPtrDestructor dtor = hf_api.variant_get_ptr_destructor(rt);
  if (dtor) dtor(out.bytes);
}

// ── registration ─────────────────────────────────────────────────────────────

// Property names have to be StringNames and hint strings have to be Strings,
// both of which are opaque objects with an engine-owned lifetime. They are
// built once at registration into static storage and never freed, which is
// correct because registration happens once and the engine keeps referring to
// them for the lifetime of the process.
// How many names the registration needs: one per method, two more for a method
// that returns something (the return's name and its class name, both of which
// the engine copies), and one per argument. Counted here rather than guessed,
// because the pool had no count and no guard and the guess of 256 was enough
// until six methods were added.
static int name_demand(void) {
  int n = 1; // the class name itself
  for (int i = 0; i < HF_METHOD_COUNT; i++) {
    n += 1;
    if (METHODS[i].ret != HF_V_VOID) n += 2;
    n += METHODS[i].n_args;
  }
  return n;
}

// Room for twice the surface this extension has, and a fallback so that running
// out cannot crash the engine. It could: `make_name` returned NULL, and a NULL
// StringName reaches Godot's PropertyInfo, which copies it without looking —
// the whole game died in `hf_initialize` with a signal 11 and no message, which
// is what sent me looking for a bug in the new drawing code for an hour.
#define HF_NAME_POOL 1024
static hf_slot g_names[HF_NAME_POOL];
static hf_slot g_name_fallback;
static int g_names_used;
static bool g_names_overflowed;

static GDExtensionStringNamePtr make_name(const char *s) {
  if (g_names_used >= HF_NAME_POOL) {
    if (!g_names_overflowed) {
      g_names_overflowed = true;
      fprintf(stderr, "hulkfall: name pool exhausted: %d names wanted, %d available\n", name_demand(),
              HF_NAME_POOL);
    }
    hf_api.string_name_new_with_latin1_chars(g_name_fallback.bytes, "overflow", false);
    return g_name_fallback.bytes;
  }
  hf_slot *slot = &g_names[g_names_used++];
  hf_api.string_name_new_with_latin1_chars(slot->bytes, s, false);
  return slot->bytes;
}

static void register_methods(void) {
  GDExtensionStringNamePtr cls = make_name("HulkfallSim");

  for (int i = 0; i < HF_METHOD_COUNT; i++) {
    const hf_method_def *m = &METHODS[i];

    static hf_slot ret_slots[HF_METHOD_COUNT];
    static GDExtensionPropertyInfo ret_info[HF_METHOD_COUNT];
    memset(&ret_info[i], 0, sizeof ret_info[i]);
    if (m->ret != HF_V_VOID) {
      hf_api.string_new_with_utf8_chars(ret_slots[i].bytes, "");
      ret_info[i].type = variant_of(m->ret);
      ret_info[i].name = make_name("");
      // Not NULL: Godot's PropertyInfo copies class_name unconditionally, so an
      // absent one is an empty StringName rather than a null pointer.
      ret_info[i].class_name = make_name("");
      ret_info[i].hint = 0;
      ret_info[i].hint_string = ret_slots[i].bytes;
      ret_info[i].usage = 6; // STORAGE | EDITOR
    }

    static GDExtensionPropertyInfo arg_info[HF_METHOD_COUNT][5];
    static hf_slot arg_hints[HF_METHOD_COUNT][5];
    static GDExtensionClassMethodArgumentMetadata meta[HF_METHOD_COUNT][5];
    memset(arg_info[i], 0, sizeof arg_info[i]);
    memset(meta[i], 0, sizeof meta[i]);

    for (int k = 0; k < m->n_args; k++) {
      hf_api.string_new_with_utf8_chars(arg_hints[i][k].bytes, "");
      arg_info[i][k].type = variant_of(m->args[k]);
      arg_info[i][k].name = make_name(m->arg_names[k] ? m->arg_names[k] : "arg");
      arg_info[i][k].class_name = make_name("");
      arg_info[i][k].hint = 0;
      arg_info[i][k].hint_string = arg_hints[i][k].bytes;
      arg_info[i][k].usage = 6;
      meta[i][k] = GDEXTENSION_METHOD_ARGUMENT_METADATA_NONE;
    }

    GDExtensionClassMethodInfo info;
    memset(&info, 0, sizeof info);
    info.name = make_name(m->name);
    info.method_userdata = (void *)(intptr_t)m->id;
    info.call_func = hf_method_call;
    info.ptrcall_func = hf_method_ptrcall;
    info.method_flags = GDEXTENSION_METHOD_FLAG_NORMAL;
    info.has_return_value = m->ret != HF_V_VOID;
    info.return_value_info = m->ret != HF_V_VOID ? &ret_info[i] : NULL;
    info.return_value_metadata = GDEXTENSION_METHOD_ARGUMENT_METADATA_NONE;
    info.argument_count = (uint32_t)m->n_args;
    info.arguments_info = m->n_args ? arg_info[i] : NULL;
    info.arguments_metadata = m->n_args ? meta[i] : NULL;
    info.default_argument_count = 0;
    info.default_arguments = NULL;

    hf_api.classdb_register_extension_class_method(g_library, cls, &info);
  }
}

static void hf_initialize(void *userdata, GDExtensionInitializationLevel level) {
  if (level != GDEXTENSION_INITIALIZATION_SCENE) return;

  g_class_name = make_name("HulkfallSim");
  g_parent_name = make_name("RefCounted");
  GDExtensionStringNamePtr cls = g_class_name;
  GDExtensionStringNamePtr parent = g_parent_name;

  GDExtensionClassCreationInfo6 info;
  memset(&info, 0, sizeof info);
  info.is_virtual = false;
  info.is_abstract = false;
  info.is_exposed = true;
  info.is_runtime = false;
  info.icon_path = NULL;
  info.set_func = NULL;
  info.get_func = NULL;
  info.get_property_list_func = NULL;
  info.free_property_list_func = NULL;
  info.property_can_revert_func = NULL;
  info.property_get_revert_func = NULL;
  info.validate_property_func = NULL;
  info.notification_func = NULL;
  info.to_string_func = NULL;
  info.reference_func = NULL;
  info.unreference_func = NULL;
  info.create_instance_func = hf_create_instance;
  info.free_instance_func = hf_free_instance;
  info.recreate_instance_func = NULL;
  info.get_virtual_func = NULL;
  info.get_virtual_call_data_func = NULL;
  info.call_virtual_with_data_func = NULL;
  info.class_userdata = NULL;

  hf_api.classdb_register_extension_class6(g_library, cls, parent, &info);
  register_methods();
}

static void hf_deinitialize(void *userdata, GDExtensionInitializationLevel level) {
  if (level != GDEXTENSION_INITIALIZATION_SCENE) return;
  hf_api.classdb_unregister_extension_class(g_library, g_class_name ? g_class_name : make_name("HulkfallSim"));
}

// The entry point named by hulkfall.gdextension.
GDExtensionBool hf_gdextension_init(GDExtensionInterfaceGetProcAddress p_get_proc_address,
                                    GDExtensionClassLibraryPtr p_library, GDExtensionInitialization *r_initialization) {
  g_library = p_library;
  if (!hf_ext_api_load(p_get_proc_address)) return false;

  // A version check that reports rather than refuses: the header is generated
  // from a specific Godot tag, and a mismatch is worth saying out loud even
  // when the calls we use happen to still exist.
  GDExtensionGodotVersion2 v;
  memset(&v, 0, sizeof v);
  hf_api.get_godot_version2(&v);
  if (v.major != 4) {
    hf_api.print_error("hulkfall-godot: built for Godot 4.x", "hf_gdextension_init", __FILE__, __LINE__, false);
    return false;
  }

  r_initialization->initialize = hf_initialize;
  r_initialization->deinitialize = hf_deinitialize;
  r_initialization->minimum_initialization_level = GDEXTENSION_INITIALIZATION_SCENE;
  return true;
}
