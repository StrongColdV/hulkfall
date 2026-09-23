// core.c — see core.h for the determinism contract.
#include "core.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ── pcg32 ────────────────────────────────────────────────────────────────────
// The reference PCG XSH-RR 32-bit generator. The multiplier and increment are
// the ones from the published paper; changing either silently changes every
// screenshot the project has ever produced, so they are spelled out here.

#define HF_PCG_MULT 6364136223846793005ULL

void hf_rng_seed(hf_rng *r, uint64_t seed, uint64_t seq) {
  r->state = 0u;
  r->inc = (seq << 1u) | 1u;
  hf_rng_u32(r);
  r->state += seed;
  hf_rng_u32(r);
}

uint32_t hf_rng_u32(hf_rng *r) {
  uint64_t old = r->state;
  r->state = old * HF_PCG_MULT + r->inc;
  uint32_t xorshifted = (uint32_t)(((old >> 18u) ^ old) >> 27u);
  uint32_t rot = (uint32_t)(old >> 59u);
  return (xorshifted >> rot) | (xorshifted << ((32u - rot) & 31u));
}

float hf_rng_f(hf_rng *r) {
  // 24 bits of mantissa is the most a float can hold without bias, so take
  // exactly that many and divide by 2^24.
  return (float)(hf_rng_u32(r) >> 8) * (1.0f / 16777216.0f);
}

float hf_rng_range(hf_rng *r, float lo, float hi) { return lo + (hi - lo) * hf_rng_f(r); }

int hf_rng_int(hf_rng *r, int lo, int hi) {
  if (hi <= lo) return lo;
  uint32_t span = (uint32_t)(hi - lo + 1);
  return lo + (int)(hf_rng_u32(r) % span);
}

bool hf_rng_chance(hf_rng *r, float p) { return hf_rng_f(r) < p; }

float hf_rng_spread(hf_rng *r, float amount) { return (hf_rng_f(r) * 2.0f - 1.0f) * amount; }

// ── args ─────────────────────────────────────────────────────────────────────

void hf_args_usage(const char *argv0) {
  fprintf(stderr,
          "usage: %s [options]\n"
          "  --shot PATH        render a frame headlessly to PATH; on its own it\n"
          "                     means \"the normal game frame\"\n"
          "  --sim SECONDS      how much simulated time to run before the shot (default 6)\n"
          "  --seed N           run seed, any integer (default 7)\n"
          "  --bot NAME         scripted pilot: idle|kite|spiral|swarm (default idle)\n"
          "  --size WxH         window / framebuffer size (default 1600x900)\n"
          "  --icon PATH        render the application icon to PATH and exit\n"
          "  --selftest         run invariant checks and exit\n"
          "  --bench            measure tick cost under load and exit\n"
          "  --cards            leave the upgrade screen open in a headless shot\n"
          "  --chest            leave the chest reveal open in a headless shot\n"
          "  --shock            leave a shockwave on screen in a headless shot\n"
          "  --styles           fill a headless shot with one round of every\n"
          "                     weapon look the table can produce\n"
          "  --strike [SCENE]   stage the aircraft fight in a headless shot:\n"
          "                     launch (default) | pd | attack\n"
          "  --bloom [AMOUNT]   enable the glow (default 0.55); costs a lot under\n"
          "                     SDL_Renderer, so it is off unless asked for\n"
          "  --fresh            ignore the saved record and start from nothing\n"
          "  --spike-export DIR dump one hull's bake and damage state for the\n"
          "                     GPU-damage spike, and exit\n"
          "  --yard-seed DIR    write every drawn hull in DIR back out as the three\n"
          "                     files the shipyard opens, with the anatomy the game\n"
          "                     guessed painted as a section map, and exit\n"
          "  --yard-out DIR     where --yard-seed writes (default: here)\n"
          "  --live             with --bench: use a real window/GPU instead of\n"
          "                     SDL's software rasteriser\n"
          "  --audio            force sound on, even headless\n"
          "  --mute             silence a live run\n",
          argv0);
}

static bool parse_size(hf_args *a, const char *s) {
  int w = 0, h = 0;
  if (sscanf(s, "%dx%d", &w, &h) != 2 || w < 320 || h < 240 || w > 7680 || h > 4320) {
    fprintf(stderr, "hulkfall: bad --size '%s' (expected WxH, e.g. 1600x900)\n", s);
    return false;
  }
  a->width = w;
  a->height = h;
  return true;
}

bool hf_args_parse(hf_args *a, int argc, char **argv) {
  *a = (hf_args){
      // No mode chosen and no --shot means there is nothing to do; the
      // parse below reports that rather than starting a game, because this
      // build has no game to start.
      .mode = HF_MODE_SHOT,
      .shot_path = NULL,
      .sim_seconds = 6.0f,
      .seed = 7,
      .bot = "idle",
      .width = 1600,
      .height = 900,
      .audio = false,
      .live = false,
      .show_cards = false,
      .show_chest = false,
      .named = false,
      .organic = false,
      .show_shock = false,
      .strike_scene = NULL,
      .yard_in = NULL,
      .yard_out = NULL,
      .bloom = 0.0f,
      .fresh = false,
      .mute = false,
  };

  // Mode flags are collected rather than assigned, so that `--shot` can stay
  // what it says — "write the frame to a file" — and compose with whichever
  // mode was asked for. Assigning the mode directly would make the last flag
  // win, and `--icon --shot x.png` would silently render the game frame instead
  // of the icon.
  //
  // There is no default view any more: the SDL build does not play, so a run
  // with no mode and no --shot is a mistake and is reported as one.
  hf_mode chosen = HF_MODE_SHOT;
  int explicit_modes = 0;

  for (int i = 1; i < argc; i++) {
    const char *arg = argv[i];
    // Every flag below takes a value; refuse a trailing flag with no operand
    // rather than reading past the end of argv.
    #define NEED_VALUE()                                                       \
      do {                                                                     \
        if (i + 1 >= argc) {                                                   \
          fprintf(stderr, "hulkfall: %s needs a value\n", arg);                \
          return false;                                                        \
        }                                                                      \
      } while (0)

    if (strcmp(arg, "--shot") == 0) {
      NEED_VALUE();
      a->shot_path = argv[++i];
    } else if (strcmp(arg, "--sim") == 0) {
      NEED_VALUE();
      a->sim_seconds = strtof(argv[++i], NULL);
      if (a->sim_seconds < 0.0f || a->sim_seconds > 3600.0f) {
        fprintf(stderr, "hulkfall: --sim out of range (0..3600)\n");
        return false;
      }
    } else if (strcmp(arg, "--seed") == 0) {
      NEED_VALUE();
      a->seed = strtoull(argv[++i], NULL, 0);
    } else if (strcmp(arg, "--bot") == 0) {
      NEED_VALUE();
      a->bot = argv[++i];
    } else if (strcmp(arg, "--size") == 0) {
      NEED_VALUE();
      if (!parse_size(a, argv[++i])) return false;
    } else if (strcmp(arg, "--named") == 0) {
      a->named = true;
    } else if (strcmp(arg, "--icon") == 0) {
      NEED_VALUE();
      // Through the same bookkeeping as every other mode. Assigning the mode
      // directly here looked fine and was silently overwritten by the
      // post-parse defaulting below — the exact bug the --ship-preview case
      // taught, reintroduced by taking a shortcut.
      chosen = HF_MODE_ICON;
      explicit_modes++;
      a->shot_path = argv[++i];
    } else if (strcmp(arg, "--selftest") == 0) {
      chosen = HF_MODE_SELFTEST;
      explicit_modes++;
    } else if (strcmp(arg, "--spike-export") == 0) {
      NEED_VALUE();
      chosen = HF_MODE_SPIKE_EXPORT;
      explicit_modes++;
      a->spike_dir = argv[++i];
    } else if (strcmp(arg, "--spike-faction") == 0) {
      NEED_VALUE();
      a->spike_faction = argv[++i];
    } else if (strcmp(arg, "--spike-size") == 0) {
      NEED_VALUE();
      a->spike_size = argv[++i];
    } else if (strcmp(arg, "--bench") == 0) {
      chosen = HF_MODE_BENCH;
      explicit_modes++;
    } else if (strcmp(arg, "--audio") == 0) {
      a->audio = true;
    } else if (strcmp(arg, "--mute") == 0) {
      a->mute = true;
    } else if (strcmp(arg, "--live") == 0) {
      a->live = true;
    } else if (strcmp(arg, "--cards") == 0) {
      a->show_cards = true;
    } else if (strcmp(arg, "--chest") == 0) {
      a->show_chest = true;
    } else if (strcmp(arg, "--bloom") == 0) {
      // Optional value: bare --bloom means the tuned default.
      if (i + 1 < argc && argv[i + 1][0] != '-') a->bloom = strtof(argv[++i], NULL);
      else a->bloom = 0.55f;
    } else if (strcmp(arg, "--shock") == 0) {
      a->show_shock = true;
    } else if (strcmp(arg, "--styles") == 0) {
      a->style_parade = true;
    } else if (strcmp(arg, "--blast") == 0) {
      // Optional age, like --bloom: bare --blast stages the peak of a large
      // explosion, and a number picks the moment. A second number sets the
      // radius, so the same staged frame can be taken at the size of a shell
      // and at the size of a battleship.
      a->blast_radius = 190.0f;
      a->blast_strength = 3;
      a->blast_age = 0.45f;
      if (i + 1 < argc && argv[i + 1][0] != '-') a->blast_age = strtof(argv[++i], NULL);
      if (i + 1 < argc && argv[i + 1][0] != '-') a->blast_radius = strtof(argv[++i], NULL);
    } else if (strcmp(arg, "--strike") == 0) {
      // Optional value, like --bloom: bare --strike stages the launch scene, and
      // the named ones are the other two moments the feature exists to produce.
      if (i + 1 < argc && argv[i + 1][0] != '-') a->strike_scene = argv[++i];
      else a->strike_scene = "launch";
    } else if (strcmp(arg, "--yard-seed") == 0) {
      NEED_VALUE();
      a->yard_in = argv[++i];
    } else if (strcmp(arg, "--yard-out") == 0) {
      NEED_VALUE();
      a->yard_out = argv[++i];
    } else if (strcmp(arg, "--organic") == 0) {
      a->organic = true;
    } else if (strcmp(arg, "--fresh") == 0) {
      a->fresh = true;
    } else if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
      hf_args_usage(argv[0]);
      exit(0);
    } else {
      fprintf(stderr, "hulkfall: unknown option '%s'\n", arg);
      hf_args_usage(argv[0]);
      return false;
    }
    #undef NEED_VALUE
  }

  if (explicit_modes > 1) {
    fprintf(stderr, "hulkfall: pick one mode, not %d of them\n", explicit_modes);
    return false;
  }

  if (explicit_modes == 1) {
    a->mode = chosen;
    // Only --shot renders a frame, so asking for a headless output next to a
    // test mode is a mistake worth reporting rather than ignoring.
    if (a->shot_path && (a->mode == HF_MODE_SELFTEST || a->mode == HF_MODE_BENCH)) {
      fprintf(stderr, "hulkfall: --shot does not apply to this mode\n");
      return false;
    }
  } else if (a->shot_path) {
    a->mode = HF_MODE_SHOT;
  }

  // The yard tool is the one thing on this side that writes files without
  // rendering a frame: it is a converter, not a mode with a picture.
  if (a->yard_in) return true;

  if (a->mode == HF_MODE_SHOT && !a->shot_path) {
    fprintf(stderr, "hulkfall: --shot requires a path\n");
    return false;
  }
  return true;
}

double hf_now(void) { return (double)SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency(); }
