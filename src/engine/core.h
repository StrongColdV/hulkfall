// core.h — the deterministic spine: RNG, fixed timestep, command line.
//
// Everything that affects the simulation flows through here. The rule the
// whole project depends on: given the same seed and the same bot, a run
// produces bit-identical frames. That is what makes a headless screenshot a
// real test rather than a pretty picture, so no simulation code may ever
// read a clock, a random device, or an uninitialised byte.
#ifndef HF_CORE_H
#define HF_CORE_H

#include <stdbool.h>
#include <stdint.h>

// ── fixed timestep ───────────────────────────────────────────────────────────
// The simulation advances in whole ticks of exactly this length. Rendering
// interpolates; nothing else is allowed to see wall-clock time.
#define HF_TICK_HZ 60
#define HF_TICK_DT (1.0f / (float)HF_TICK_HZ)

// ── deterministic RNG (pcg32) ────────────────────────────────────────────────
// Small, fast, and reproducible across machines because it is pure integer
// math — no floating point, no libc rand().
typedef struct {
  uint64_t state;
  uint64_t inc;
} hf_rng;

void     hf_rng_seed(hf_rng *r, uint64_t seed, uint64_t seq);
uint32_t hf_rng_u32(hf_rng *r);
float    hf_rng_f(hf_rng *r);                            // [0, 1)
float    hf_rng_range(hf_rng *r, float lo, float hi);    // [lo, hi)
int      hf_rng_int(hf_rng *r, int lo, int hi);          // inclusive
bool     hf_rng_chance(hf_rng *r, float p);
// Signed noise in [-1, 1) — the workhorse for spreading debris and scatter.
float    hf_rng_spread(hf_rng *r, float amount);

// ── run modes ────────────────────────────────────────────────────────────────
typedef enum {
  HF_MODE_SHOT,          // headless: simulate N seconds of the run, write one PNG
  HF_MODE_SELFTEST,      // invariants, exit non-zero on failure
  HF_MODE_BENCH,         // tick cost under a synthetic load
  HF_MODE_ICON,          // renders the application icon and exits
  HF_MODE_SPIKE_EXPORT,  // dumps one hull's bake and damage state for the GPU spike
} hf_mode;

typedef struct {
  hf_mode mode;
  const char *shot_path;
  float sim_seconds;
  uint64_t seed;
  const char *bot;       // scripted pilot for reproducible runs
  int width, height;
  bool audio;
  // Forces a real window even in modes that default to headless. The headless
  // path uses SDL's software rasteriser, which is the right choice for a
  // reproducible test but is several times slower than the GPU the game
  // actually ships on — so a performance number is only meaningful with this
  // set, and a screenshot only matches the player's view with it too.
  bool live;
  // Holds the upgrade screen open at the end of a headless run. A headless run
  // normally picks its cards from the seeded stream so that it stays
  // reproducible, which means the screen is never on camera; this is how it
  // gets reviewed.
  bool show_cards;
  // Holds the chest reveal open at the end of a headless run, for the same
  // reason show_cards exists: a headless run resolves its own chests, so the
  // screen that is the whole point of them is never on camera.
  bool show_chest;
  // Parade only: show the named hulls instead of the rolled fleet. The nine
  // hand-authored ships are the ones a player is supposed to recognise, so
  // there has to be a way to look at all of them at once — they are spread
  // across three levels and four bosses, which is four hours of play per look.
  bool named;
  // Sandbox only: every hull on the field is a living one. Exists because the
  // flesh and blood work is impossible to review in a normal run — the organic
  // level is five minutes in and behind three bosses — and a feature nobody
  // can look at is a feature nobody can check.
  bool organic;
  // Raises a shockwave at the end of a headless run, for review. Same reason
  // --chest and --cards exist: the mechanic only happens when something large
  // dies, which is not a moment that can be scheduled from the command line.
  bool show_shock;
  // Stages the aircraft fight at the end of a headless run, for review — one of
  // "launch", "pd" or "attack", or NULL for an ordinary frame. A carrier decides
  // for itself when to fly a wing and a point-defence mount decides for itself
  // when to fire, so neither moment can be reached with a seed; this builds the
  // scene by hand out of the game's own parts.
  const char *strike_scene;
  // `--yard-seed DIR`, with `--yard-out DIR` for where the files go. Writes
  // every drawn hull in DIR back out as the three files the shipyard opens, with
  // the anatomy the game *guessed* painted as a section map — so the guesses can
  // be corrected with a mouse instead of argued with. Needs no --shot: it is a
  // tool, not a mode with a picture.
  const char *yard_in;
  const char *yard_out;
  // Shot only: fills the frame with one round of every weapon look the table
  // can produce. Exists because the styles are otherwise only visible by
  // accident, a few at a time, in whatever a run happened to be doing.
  bool style_parade;
  // Shot only: radius of a single staged explosion, or 0 for none. Paired with
  // `blast_age`, which says how far into the explosion the frame is taken — the
  // peak of a fireball is a fifth of a second wide and cannot be caught by
  // playing until a capital ship happens to die.
  float blast_radius;
  float blast_age;
  int blast_strength;
  // Glow strength, 0 for off. Off by default because it measured at more than
  // the entire rest of the frame under SDL_Renderer — see the README.
  float bloom;
  // Ignores the saved record. Every balance measurement uses this, so that a
  // result describes the game rather than how long the machine has been
  // playing it.
  bool fresh;
  // Spike only: where to write the exported hull, module map and damage state.
  // The GPU-damage experiment needs both renderers fed the identical state, and
  // the only way to guarantee that is to have the C build write it down.
  const char *spike_dir;
  // Spike only: which hull to export. Defaults to a Hegemony destroyer, but the
  // living hulls take a different branch of every damage pass, so verifying the
  // shader means exporting more than one of these.
  const char *spike_faction;
  const char *spike_size;
  // Silence a live run. Sound is on by default when there is a window and off
  // in every headless mode, because opening an audio device on a machine with
  // no sound server is a slow way to fail a test.
  bool mute;
} hf_args;

// Parses argv. Unknown flags are an error, not a silent default — a typo in a
// verification command must fail loudly instead of quietly testing nothing.
// Returns false and prints the problem to stderr on bad input.
bool hf_args_parse(hf_args *a, int argc, char **argv);
void hf_args_usage(const char *argv0);

// ── timing ───────────────────────────────────────────────────────────────────
// Monotonic seconds, used ONLY by the real-time loop to decide how many ticks
// are due. Never called from inside the simulation.
double hf_now(void);

#endif // HF_CORE_H
