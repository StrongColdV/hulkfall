// hf_bridge_check.c — exercises the bridge without Godot.
//
// The bridge deliberately knows nothing about Godot: it takes numbers in and
// gives numbers out. That makes it testable on its own, which matters because
// when a port goes wrong the question is always *which side* went wrong. This
// answers it for the C side — it starts a run, steps it, pulls a snapshot and
// dumps a sprite as a PNG, so the pixels Godot will receive can be looked at
// before Godot is involved at all.
//
//   make check
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "engine/png.h"
#include "engine/snd.h"
#include "hf_bridge.h"

// FNV-1a. Any hash would do; this one has no state, no allocation and no
// library, which is what a check that runs on every build wants.
static uint64_t fnv1a(const void *data, size_t n, uint64_t h) {
  const uint8_t *p = (const uint8_t *)data;
  for (size_t i = 0; i < n; i++) {
    h ^= p[i];
    h *= 1099511628211ull;
  }
  return h;
}

// One fresh run of `ticks` ticks, leaving the hash of each tick's snapshot in
// `out`. Returns the number of ticks hashed, or -1 if the run would not start.
static int run_hashed(uint64_t seed, const char *bot, int ticks, uint64_t *out, float *f32, int32_t *i32) {
  hf_bridge hb;
  if (!hf_bridge_start(&hb, seed, bot, 800, 600)) return -1;
  for (int t = 0; t < ticks; t++) {
    hf_bridge_step(&hb, HF_TICK_DT);
    const int nf = hf_bridge_snapshot(&hb, f32, HF_SNAP_FLOAT_CAP, i32, HF_SNAP_INT_CAP);
    uint64_t h = 1469598103934665603ull;
    h = fnv1a(f32, (size_t)nf * sizeof(float), h);
    h = fnv1a(i32, (size_t)hb.i32_n * sizeof(int32_t), h);
    out[t] = h;
  }
  hf_bridge_stop(&hb);
  return ticks;
}

static uint8_t *read_whole_sprite(hf_bridge *br, int handle, int *w, int *h) {
  int32_t meta[4];
  if (!hf_bridge_sprite_meta(br, handle, meta) || meta[0] <= 0) return NULL;
  *w = meta[0];
  *h = meta[1];
  uint8_t *px = malloc((size_t)(*w) * (*h) * 4);
  if (!px) return NULL;
  if (!hf_bridge_sprite_pixels(br, handle, px)) {
    free(px);
    return NULL;
  }
  return px;
}

int main(int argc, char **argv) {
  const uint64_t seed = argc > 1 ? strtoull(argv[1], NULL, 10) : 7;
  const float seconds = argc > 2 ? strtof(argv[2], NULL) : 20.0f;
  const char *bot = argc > 3 ? argv[3] : "duel";

  hf_bridge br;
  if (!hf_bridge_start(&br, seed, bot, 1600, 900)) {
    fprintf(stderr, "start failed: %s\n", hf_bridge_last_error());
    return 1;
  }

  static float f32[HF_SNAP_FLOAT_CAP];
  static int32_t i32[HF_SNAP_INT_CAP];

  const int ticks = (int)(seconds * HF_TICK_HZ);
  int last_floats = 0, last_ints = 0;
  int ships = 0, shots = 0, fx = 0, debris = 0;
  int sprites_seen = 0;
  int max_sprite_w = 0, max_sprite_h = 0;
  // Muzzle flashes, tallied across the run rather than sampled at the end: a
  // flash lives a fraction of a second, so the odds of the final tick happening
  // to be one are exactly the odds of a screenshot test passing by luck.
  int flash_ticks = 0, flash_max = 0, flash_bad = 0;
  int layout_bad = 0;
  int input_bad = 0;
  int determinism_bad = 0;

  for (int t = 0; t < ticks; t++) {
    hf_bridge_step(&br, HF_TICK_DT);
    last_floats = hf_bridge_snapshot(&br, f32, HF_SNAP_FLOAT_CAP, i32, HF_SNAP_INT_CAP);
    last_ints = br.i32_n;
    ships = (int)f32[HF_SH_N_SHIPS];
    shots = (int)f32[HF_SH_N_SHOTS];
    fx = (int)f32[HF_SH_N_FX];
    debris = (int)f32[HF_SH_N_DEBRIS];

    // ── the flash section ──
    const int n_flash = (int)f32[HF_SH_N_FLASH];
    if (n_flash > 0) flash_ticks++;
    if (n_flash > flash_max) flash_max = n_flash;
    {
      const int at = HF_SNAP_HEADER + HF_SNAP_CAMERA + HF_SNAP_STATS +
                     (int)f32[HF_SH_N_SHIPS] * HF_SNAP_SHIP + shots * HF_SNAP_SHOT;
      for (int k = 0; k < n_flash; k++) {
        const float *r = &f32[at + k * HF_SNAP_FLASH];
        // A flash is on one of the player's own hardpoints, so it is inside the
        // world and near a ship. A record that is not is a stride or offset bug
        // rather than a cosmetic one, and it is the shape of mistake that has
        // already cost this project two afternoons.
        if (!(r[HF_SM_X] > -1e6f && r[HF_SM_X] < 1e6f && r[HF_SM_Y] > -1e6f && r[HF_SM_Y] < 1e6f)) flash_bad++;
        if (!(r[HF_SM_T] > 0.0f && r[HF_SM_T] <= 1.0f)) flash_bad++;
        if (r[HF_SM_SIZE] <= 0.0f || r[HF_SM_SIZE] > 500.0f) flash_bad++;
        // Colour is 0..1 everywhere in a snapshot: the weapon table keeps
        // `int rgb[3]` in 0..255 for the C renderer's sake, and the writer is
        // supposed to divide. Emitting 0..255 does not look broken, because the
        // reader clamps — it looks white. Every muzzle flash in the Godot build
        // was white for exactly that reason, and it was found by eye in a debug
        // dump rather than by anything failing. Hence this.
        if (r[HF_SM_R] < 0.0f || r[HF_SM_R] > 1.0f || r[HF_SM_G] < 0.0f || r[HF_SM_G] > 1.0f ||
            r[HF_SM_B] < 0.0f || r[HF_SM_B] > 1.0f) {
          flash_bad++;
        }
        if (r[HF_SM_R] + r[HF_SM_G] + r[HF_SM_B] <= 0.0f) flash_bad++;
      }
    }

    // ── and the layout itself ──
    //
    // Every section is a running sum of the counts in the header, so the total
    // the writer produced must equal the total the reader's arithmetic predicts.
    // If a section is inserted and one of the two is not updated, this is the
    // line that says so, instead of a misread float somewhere deep in a frame.
    {
      const int n_ships = (int)f32[HF_SH_N_SHIPS];
      const int expect = HF_SNAP_HEADER + HF_SNAP_CAMERA + HF_SNAP_STATS + n_ships * HF_SNAP_SHIP +
                         shots * HF_SNAP_SHOT + n_flash * HF_SNAP_FLASH + fx * HF_SNAP_FX +
                         (int)f32[HF_SH_N_DEBRIS] * HF_SNAP_DEBRIS + (int)f32[HF_SH_N_SHOCKS] * HF_SNAP_SHOCK +
                         (int)f32[HF_SH_N_SHOTFX] * HF_SNAP_SHOTFX + (int)f32[HF_SH_N_DRONES] * HF_SNAP_DRONE +
                         (int)f32[HF_SH_N_LOOT] * HF_SNAP_LOOT + n_ships * HF_SHIELD_RIPPLES * HF_SNAP_RIPPLE +
                         (int)f32[HF_SH_N_STRIKE] * HF_SNAP_STRIKE;
      if (expect != last_floats) layout_bad++;
    }
  }

  // Count the live sprites and find the biggest, which is the one whose
  // readback is most likely to expose a stride bug.
  for (int h = 1; h < HF_SPRITE_MAX; h++) {
    int32_t meta[4];
    if (!hf_bridge_sprite_meta(&br, h, meta)) continue;
    sprites_seen++;
    if (meta[0] > max_sprite_w) max_sprite_w = meta[0];
    if (meta[1] > max_sprite_h) max_sprite_h = meta[1];
  }


  printf("hulkfall bridge check\n");
  printf("  seed          %llu  bot %s  %.0fs\n", (unsigned long long)seed, bot, seconds);
  printf("  snapshot      %d floats, %d ints (caps %d / %d)\n", last_floats, last_ints, HF_SNAP_FLOAT_CAP,
         HF_SNAP_INT_CAP);
  printf("  scene         %d ships, %d shots, %d particles, %d wreck pieces\n", ships, shots, fx, debris);
  const int stats = HF_SNAP_HEADER + HF_SNAP_CAMERA;
  printf("  run           time %.1fs  outcome %d  level %d  kills %.0f\n", br.battle.run_time,
         (int)f32[HF_SH_OUTCOME], (int)f32[HF_SH_LEVEL], f32[stats + HF_SS_KILLS]);
  printf("  player        hull %.2f  shield %.2f  state %d  lvl %.0f  boss %.0f\n", f32[stats + HF_SS_HULL_FRAC],
         f32[stats + HF_SS_SHIELD_FRAC], (int)f32[stats + HF_SS_SHIELD_STATE], f32[stats + HF_SS_LEVEL],
         f32[stats + HF_SS_BOSSES]);
  printf("  sprites       %d live, largest %dx%d\n", sprites_seen, max_sprite_w, max_sprite_h);
  printf("  flashes       %d ticks with one, at most %d at once, %d bad records\n", flash_ticks, flash_max,
         flash_bad);
  printf("  layout        %d ticks where the sections did not add up\n", layout_bad);

  // Sample the first ship record so the reader's offsets can be eyeballed
  // against the writer's.
  const int ships_at = HF_SNAP_HEADER + HF_SNAP_CAMERA + HF_SNAP_STATS;
  if (ships > 0) {
    printf("  ship[0]       sprite %d flags 0x%02x tier %d design %d size %d mat %d mods %d\n", i32[HF_SSI_SPRITE],
           i32[HF_SSI_FLAGS], i32[HF_SSI_TIER], i32[HF_SSI_DESIGN], i32[HF_SSI_SIZE], i32[HF_SSI_MATERIAL],
           i32[HF_SSI_MODS_ALIVE]);
    printf("  ship[0]       pos %.0f,%.0f rot %.1f scale %.4f hull %.2f\n", f32[ships_at + HF_SSH_X],
           f32[ships_at + HF_SSH_Y], f32[ships_at + HF_SSH_ROT], f32[ships_at + HF_SSH_WORLD_PER_PX],
           f32[ships_at + HF_SSH_HULL_FRAC]);
  }

  // Prove the pixel path: read a live sprite back and write it as a PNG, so the
  // artwork can be inspected rather than assumed.
  int handle = 0;
  for (int h = 1; h < HF_SPRITE_MAX; h++) {
    int32_t meta[4];
    if (!hf_bridge_sprite_meta(&br, h, meta) || meta[0] <= 0) continue;
    if (meta[0] == max_sprite_w) {
      handle = h;
      break;
    }
  }
  if (handle) {
    int w = 0, h = 0;
    uint8_t *px = read_whole_sprite(&br, handle, &w, &h);
    if (!px) {
      printf("  sprite read   FAILED: %s\n", hf_bridge_last_error());
    } else {
      // Count the opaque pixels: a sprite that read back as all-zero would
      // still be a valid PNG, and would look like a rendering bug in Godot
      // rather than a readback bug here.
      long opaque = 0;
      for (long i = 0; i < (long)w * h; i++) {
        if (px[i * 4 + 3] > 0) opaque++;
      }
      SDL_Surface *surf = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, px, w * 4);
      if (surf) {
        hf_png_save("bridge-sprite.png", surf);
        SDL_DestroySurface(surf);
      }
      printf("  sprite read   handle %d  %dx%d  %ld opaque px (%.1f%%)\n", handle, w, h, opaque,
             100.0 * (double)opaque / ((double)w * h));
      printf("                wrote bridge-sprite.png\n");
      free(px);
    }
  }

  // ── sound ──
  //
  // Nobody here can hear anything, so the claims are the ones that can be
  // checked: every event has a sound behind it, and no sound is silent. That
  // second one matters — a mixer that "initialises without error" and produces
  // silence is the exact failure mode audio has and screenshots do not.
  static float pcm[HF_SND_MAX_FRAMES * 2];
  const int n_snd = hf_bridge_sound_count();
  int silent = 0, total_frames = 0, shortest = HF_SND_MAX_FRAMES, longest = 0;
  for (int id = 0; id < n_snd; id++) {
    const int frames = hf_bridge_sound_render(&br, id, pcm, HF_SND_MAX_FRAMES);
    if (frames <= 0) {
      silent++;
      continue;
    }
    float peak = 0.0f;
    for (int i = 0; i < frames * 2; i++) {
      const float v = pcm[i] < 0.0f ? -pcm[i] : pcm[i];
      if (v > peak) peak = v;
    }
    if (peak < 0.001f) silent++;
    total_frames += frames;
    if (frames < shortest) shortest = frames;
    if (frames > longest) longest = frames;
  }
  printf("  sound         %d events, %d silent, %d frames total (%.2fs shortest, %.2fs longest)\n", n_snd, silent,
         total_frames, (double)shortest / HF_SND_RATE, (double)longest / HF_SND_RATE);

  // Re-run a short stretch with capture on, to prove the event stream a host
  // would play is actually populated.
  static float ev[HF_SND_EVENT_CAP];
  hf_snd_capture(true);
  int captured = 0, loudest_at = -1;
  float loudest = 0.0f;
  for (int t = 0; t < 600; t++) {
    hf_bridge_step(&br, HF_TICK_DT);
    const int n = hf_bridge_sound_events(&br, ev, HF_SND_EVENT_CAP);
    for (int i = 0; i < n; i++) {
      captured++;
      if (ev[i * HF_SND_EVENT_STRIDE + 3] > loudest) {
        loudest = ev[i * HF_SND_EVENT_STRIDE + 3];
        loudest_at = (int)ev[i * HF_SND_EVENT_STRIDE];
      }
    }
  }
  printf("  sound events  %d captured over 10s, loudest gain %.2f (id %d)\n", captured, loudest, loudest_at);
  if (captured == 0) {
    printf("  FAIL: the mixer produced no events; a window would play nothing\n");
  }
  if (silent > 0) {
    printf("  FAIL: %d sounds render as silence\n", silent);
  }

  hf_bridge_stop(&br);
  // ── a person at the controls ─────────────────────────────────────────────
  //
  // The bug this exists for: with `bot` set to NULL — which is what the host
  // does the moment the player touches anything — the simulation zeroed the
  // input axes at the top of every tick and read them at the bottom, while the
  // host filled them in between. The ship flew itself and answered nothing, and
  // every other check in this file passed, because a bot flying the ship is
  // exactly what the other checks expect.
  //
  // So: no bot, full thrust on one axis, and the hull has to move that way.
  {
    hf_bridge hb;
    if (!hf_bridge_start(&hb, seed, "duel", 800, 600)) {
      printf("  input         could not start a second run to test\n");
      input_bad = 1;
    } else {
      hb.battle.bot = NULL; // what reset_input() does
      const float x0 = hb.battle.player.x;
      for (int t = 0; t < 30; t++) {
        hb.battle.in_x = 1.0f; // hard to starboard, every tick
        hb.battle.in_y = 0.0f;
        hb.battle.aim_valid = false;
        hf_bridge_step(&hb, HF_TICK_DT);
      }
      const float moved = hb.battle.player.x - x0;
      printf("  input         half a second of full thrust moved the hull %.1f units\n", moved);
      if (moved < 20.0f) {
        printf("  input         FAILED: the caller's input was not honoured\n");
        input_bad = 1;
      }
      hf_bridge_stop(&hb);
    }
  }

  // ── the same seed twice, without a renderer ───────────────────────────────
  //
  // The same seed has to produce the same run. That was checked by rendering a
  // PNG in each build and comparing the files, which asks a question about
  // arithmetic through the renderer, and so needs a renderer present to answer
  // it — a GPU, or a software rasteriser, and a person to keep a queue running.
  //
  // Hashing the snapshot asks it directly. The snapshot is everything the
  // renderer is allowed to see, and it is written by the same function both
  // builds share, so two runs that hash the same have nothing left to draw
  // differently. Per tick rather than once at the end, so a divergence is
  // reported at the tick it starts instead of as "these differ somewhere".
  {
    static uint64_t hash_a[8192], hash_b[8192];
    const int want = ticks < 8192 ? ticks : 8192;
    const int got_a = run_hashed(seed, bot, want, hash_a, f32, i32);
    const int got_b = run_hashed(seed, bot, want, hash_b, f32, i32);

    int first_bad = -1;
    if (got_a < 0 || got_b < 0) {
      printf("  determinism   could not start a second run to compare\n");
      determinism_bad = 1;
    } else if (got_a != got_b) {
      first_bad = got_a < got_b ? got_a : got_b;
    } else {
      for (int t = 0; t < got_a; t++) {
        if (hash_a[t] != hash_b[t]) {
          first_bad = t;
          break;
        }
      }
    }

    if (first_bad >= 0) {
      printf("  determinism   FAILED: seed %llu diverged at tick %d\n", (unsigned long long)seed, first_bad);
      determinism_bad = 1;
    } else if (!determinism_bad) {
      // The fingerprint is a fold over every tick, not the last one. The last
      // tick's hash was printed here first, and it is a bad fingerprint: a tick
      // with no muzzle flash does not change when the flash colour does, so a
      // real change to the snapshot looked like no change at all. The check
      // itself was never wrong — it compares run against run, tick for tick —
      // but a diagnostic that cannot move is worse than none.
      uint64_t whole = 1469598103934665603ull;
      for (int t = 0; t < got_a; t++) whole = fnv1a(&hash_a[t], sizeof hash_a[t], whole);
      printf("  determinism   %d ticks of seed %llu hashed the same twice; whole run %016llx\n", got_a,
             (unsigned long long)seed, (unsigned long long)whole);
    }
  }

  if (flash_bad || layout_bad || input_bad || determinism_bad) return 1;
  return 0;
}
