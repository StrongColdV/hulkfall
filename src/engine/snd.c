// snd.c — see snd.h.
#define _POSIX_C_SOURCE 200809L // readlink, for finding the assets

#include "snd.h"

#include "engine/wav.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <SDL3/SDL.h>

#ifdef _WIN32
#include <windows.h>
#endif

#define HF_SND_VOICES 32

// One description of a sound. Everything is a sine sweeping between two
// frequencies, mixed with noise, shaped by an envelope. That is enough
// vocabulary for a weapon, an explosion and a chime, and it is small enough to
// read in one screen.
typedef struct {
  float f0, f1;    // frequency at the start and the end, in hertz
  float dur;       // seconds
  float attack;    // fraction of the duration spent rising
  float noise;     // 0 = pure tone, 1 = pure noise
  float gain;
  float curve;     // exponent on the decay: >1 is a sharper snap

  // A second oscillator, detuned against the first. One sine and some noise is
  // a beep; two that beat against each other is a machine. `detune` is a ratio
  // — 1.0 means no second voice — and `body` is how much of it to mix in.
  float detune;
  float body;

  // A click at the very start: a couple of milliseconds of noise, which is
  // what an ear reads as "something mechanical happened" rather than "a tone
  // started". Real weapons have one and synthesised ones usually do not.
  float click;
} hf_snd_def;

static const hf_snd_def HF_SND_DEFS[HF_SND_COUNT] = {
    // Weapons: short, and each with a shape the ear can learn.
    [HF_SND_SHOT_AUTOCANNON] = {520.0f, 180.0f, 0.085f, 0.02f, 0.45f, 0.42f, 2.4f, 1.50f, 0.35f, 0.50f},
    [HF_SND_SHOT_RAILGUN] = {1700.0f, 220.0f, 0.32f, 0.01f, 0.35f, 0.60f, 1.6f, 2.02f, 0.30f, 0.70f},
    [HF_SND_SHOT_MORTAR] = {180.0f, 70.0f, 0.22f, 0.03f, 0.55f, 0.50f, 2.0f, 1.49f, 0.40f, 0.60f},
    [HF_SND_SHOT_MISSILE] = {700.0f, 1400.0f, 0.26f, 0.35f, 0.85f, 0.34f, 1.2f, 1.25f, 0.25f, 0.30f},
    [HF_SND_SHOT_PD] = {900.0f, 420.0f, 0.055f, 0.02f, 0.30f, 0.30f, 2.6f, 1.80f, 0.30f, 0.40f},
    [HF_SND_SHOT_BEAM] = {300.0f, 190.0f, 0.30f, 0.06f, 0.22f, 0.36f, 1.1f, 1.01f, 0.45f, 0.10f},
    [HF_SND_SHOT_FLAK] = {420.0f, 120.0f, 0.16f, 0.01f, 0.80f, 0.38f, 2.0f, 1.60f, 0.35f, 0.60f},
    [HF_SND_SHOT_PLASMA] = {140.0f, 46.0f, 0.42f, 0.08f, 0.40f, 0.55f, 1.4f, 1.50f, 0.40f, 0.50f},
    [HF_SND_SHOT_ION] = {1100.0f, 300.0f, 0.24f, 0.05f, 0.25f, 0.44f, 1.5f, 2.50f, 0.35f, 0.50f},
    [HF_SND_SHOT_ARC] = {1500.0f, 500.0f, 0.14f, 0.01f, 0.90f, 0.40f, 2.2f, 3.10f, 0.30f, 0.60f},
    [HF_SND_SHOT_MINE] = {240.0f, 90.0f, 0.20f, 0.03f, 0.60f, 0.34f, 1.8f, 1.40f, 0.30f, 0.40f},
    [HF_SND_SHOT_DRONE] = {760.0f, 300.0f, 0.07f, 0.02f, 0.40f, 0.24f, 2.4f, 1.70f, 0.28f, 0.40f},

    // Impacts and explosions: noise with weight behind it.
    [HF_SND_IMPACT_FLESH] = {240.0f, 90.0f, 0.16f, 0.02f, 0.72f, 0.40f, 1.7f, 1.35f, 0.40f, 0.30f},
    [HF_SND_IMPACT] = {340.0f, 120.0f, 0.09f, 0.005f, 0.85f, 0.32f, 2.6f, 1.90f, 0.35f, 0.70f},
    [HF_SND_SHIELD_HIT] = {1400.0f, 900.0f, 0.12f, 0.01f, 0.35f, 0.26f, 2.0f, 2.40f, 0.35f, 0.40f},
    [HF_SND_EXPLOSION_SMALL] = {220.0f, 60.0f, 0.45f, 0.005f, 0.95f, 0.55f, 1.5f, 1.30f, 0.35f, 0.80f},
    [HF_SND_EXPLOSION_BIG] = {120.0f, 32.0f, 1.10f, 0.005f, 0.92f, 0.80f, 1.2f, 1.20f, 0.45f, 0.90f},
    [HF_SND_SECTION_TORN] = {300.0f, 80.0f, 0.24f, 0.01f, 0.88f, 0.30f, 1.7f, 1.30f, 0.40f, 0.60f},

    // The interface: the only sounds that are allowed to be pleasant.
    [HF_SND_PICKUP] = {700.0f, 1500.0f, 0.09f, 0.08f, 0.0f, 0.20f, 1.0f, 2.00f, 0.30f, 0.10f},
    [HF_SND_LEVEL_UP] = {520.0f, 1180.0f, 0.46f, 0.05f, 0.05f, 0.34f, 1.3f, 1.50f, 0.35f, 0.05f},
    [HF_SND_UI_CLICK] = {880.0f, 620.0f, 0.06f, 0.02f, 0.10f, 0.26f, 2.0f, 2.00f, 0.25f, 0.30f},
    [HF_SND_BOSS_ARRIVE] = {90.0f, 44.0f, 1.60f, 0.10f, 0.55f, 0.70f, 1.1f, 1.25f, 0.50f, 0.50f},
};

// A recorded sound, and the set of variants it was loaded with.
//
// Variants matter more than they look: a fight fires the same explosion a
// hundred times, and a hundred identical plays is the single fastest way to
// make a game sound cheap. Each play picks a variant and detunes it slightly.
typedef struct {
  hf_wav wav;
  bool loaded;
} hf_sample;

#define HF_SAMPLE_VARIANTS 4

typedef struct {
  hf_sample variants[HF_SAMPLE_VARIANTS];
  int n;
  float gain;
  float jitter; // fraction of pitch spread applied per play
} hf_sample_set;

// One set per sound id. Empty means synthesise.
static hf_sample_set SAMPLES[HF_SND_COUNT];

typedef struct {
  bool active;
  const hf_snd_def *def; // NULL when this voice is playing a recording
  const hf_sample *sample;
  double pos;   // fractional read position, for resampling
  float step;   // source rate over output rate, times the detune
  float phase;
  float t;      // seconds since the voice started
  float gain;
  float pan;    // -1 left, +1 right
  uint32_t rng;
} hf_voice;

static struct {
  bool enabled;
  bool ready;
  SDL_AudioStream *stream;
  hf_voice voices[HF_SND_VOICES];
  int next; // round robin thief
  float master;
  uint32_t rng;
  float peak; // what the last block peaked at, for the self-test
  // How many voices have been started on a recording since the bank was built.
  // The seven files were loaded, counted and reported for as long as they have
  // existed and never once played; a counter is the difference between "the bank
  // has them" and "the game uses them", and only the second one is audible.
  uint64_t recordings;
} S;

// A small xorshift, because the audio thread must not touch the simulation's
// generator: the sim's stream has to stay reproducible, and the noise in a
// gunshot has no business changing it.
static inline float noise_of(uint32_t *s) {
  *s ^= *s << 13;
  *s ^= *s >> 17;
  *s ^= *s << 5;
  return ((float)(*s & 0xFFFFu) / 32768.0f) - 1.0f;
}

// The mixer itself: fills `buf` with `n` stereo frames.
//
// Separated from the device callback so that a test can render a block without
// a sound card. Called from the audio thread in the real game, where it must
// not lock, allocate, or read anything the game thread is writing.
static void mix_block(float *buf, int n) {
  memset(buf, 0, sizeof(float) * 2 * (size_t)n);
  const float dt = 1.0f / (float)HF_SND_RATE;

  for (int v = 0; v < HF_SND_VOICES; v++) {
    hf_voice *vo = &S.voices[v];
    if (!vo->active) continue;
    if (vo->sample) {
      // ── a recording ──
      const int16_t *pcm = vo->sample->wav.pcm;
      const int frames = vo->sample->wav.frames;
      for (int i = 0; i < n; i++) {
        const int idx = (int)vo->pos;
        if (idx >= frames - 1) {
          vo->active = false;
          break;
        }
        // Linear interpolation between the two neighbouring frames: the
        // sources are 22050 Hz and the mixer runs at 48000, so nearly every
        // output sample lands between two input ones.
        const float frac = (float)(vo->pos - (double)idx);
        const float a = (float)pcm[idx];
        const float b = (float)pcm[idx + 1];
        const float v = (a + (b - a) * frac) * (1.0f / 32768.0f) * vo->gain;

        // The same constant-power pan the synthesiser uses, so a recording
        // and a synthesised sound sit in the same space.
        const float ang = (vo->pan + 1.0f) * 0.25f * 3.14159265f;
        buf[i * 2 + 0] += v * cosf(ang);
        buf[i * 2 + 1] += v * sinf(ang);
        vo->pos += (double)vo->step;
      }
      continue;
    }

    const hf_snd_def *d = vo->def;
    if (!d) {
      vo->active = false;
      continue;
    }

    for (int i = 0; i < n; i++) {
      if (vo->t >= d->dur) {
        vo->active = false;
        break;
      }
      const float u = vo->t / d->dur;

      // Frequency sweeps linearly. A weapon's character is mostly in which way
      // it sweeps: down is a gun, up is a launch.
      const float f = d->f0 + (d->f1 - d->f0) * u;
      vo->phase += f * dt;
      if (vo->phase >= 1.0f) vo->phase -= 1.0f;

      // Envelope: a short rise then a decay whose sharpness is per sound.
      float env;
      if (u < d->attack) {
        env = d->attack > 0.0f ? u / d->attack : 1.0f;
      } else {
        const float k = (u - d->attack) / (1.0f - d->attack);
        env = powf(1.0f - k, d->curve);
      }

      const float tone = sinf(vo->phase * 6.2831853f);
      const float noise = noise_of(&vo->rng);

      float osc = tone;
      if (d->body > 0.0f) {
        // The second voice is a phase-locked multiple, so the two never drift
        // apart over a long sound; the beating is in the ratio, not in time.
        osc = tone * (1.0f - d->body) + sinf(vo->phase * 6.2831853f * d->detune) * d->body;
      }

      float s = (osc * (1.0f - d->noise) + noise * d->noise) * env * vo->gain;

      // The click rides on top of the envelope rather than inside it, so it
      // stays a transient however long the sound is.
      if (d->click > 0.0f) {
        const float ct = d->dur * 0.012f;
        if (vo->t < ct) s += noise * (1.0f - vo->t / ct) * d->click * vo->gain;
      }

      const float sample = s;

      // Constant-power pan: the two channels keep the same total energy as the
      // source moves across, so a sound does not get louder in the middle.
      const float ang = (vo->pan + 1.0f) * 0.25f * 3.14159265f;
      buf[i * 2 + 0] += sample * cosf(ang);
      buf[i * 2 + 1] += sample * sinf(ang);

      vo->t += dt;
    }
    if (vo->t >= d->dur) vo->active = false;
  }

  // One soft clip at the end rather than a limiter: a fight is loud and the
  // alternative is distorting anyway, so it may as well be deliberate.
  float peak = 0.0f;
  for (int i = 0; i < n * 2; i++) {
    float s = buf[i] * S.master;
    if (s > 1.0f) s = 1.0f;
    if (s < -1.0f) s = -1.0f;
    const float a = fabsf(s);
    if (a > peak) peak = a;
    buf[i] = s;
  }
  S.peak = peak;
}

static void SDLCALL audio_callback(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount) {
  (void)userdata;
  (void)total_amount;
  if (additional_amount <= 0) return;
  const int frames = additional_amount / (int)(sizeof(float) * 2);
  if (frames <= 0) return;

  static float buf[4096 * 2];
  const int n = frames < 4096 ? frames : 4096;
  mix_block(buf, n);
  SDL_PutAudioStreamData(stream, buf, n * 2 * (int)sizeof(float));
}

// ── capture ──────────────────────────────────────────────────────────────────
//
// When the game runs inside a host that owns audio — a window with its own
// engine — the mixer's samples are not what gets heard, so it is asked for the
// list of events instead. Capture is a plain ring buffer: it never blocks, and
// an event arriving when it is full is dropped, which is the same choice the
// voice pool makes when it steals the oldest voice.
//
// The event carries the position rather than a finished pan because the host
// knows its own listener, and carries the attenuation the mixer already worked
// out so that distance still sounds the same as it did in the standalone build.
static struct {
  hf_snd_event items[HF_SND_CAPTURE_MAX];
  int head, tail;
  bool on;
} CAP;

void hf_snd_capture(bool on) {
  CAP.on = on;
  CAP.head = CAP.tail = 0;
}

int hf_snd_capture_take(hf_snd_event *out, int cap) {
  if (!out || cap <= 0) return 0;
  int n = 0;
  while (n < cap && CAP.tail != CAP.head) {
    out[n++] = CAP.items[CAP.tail];
    CAP.tail = (CAP.tail + 1) % HF_SND_CAPTURE_MAX;
  }
  return n;
}

static void capture_push(hf_snd_id id, bool positional, float x, float y, float gain) {
  if (!CAP.on) return;
  const int next = (CAP.head + 1) % HF_SND_CAPTURE_MAX;
  if (next == CAP.tail) return; // full: the newest event loses
  CAP.items[CAP.head] = (hf_snd_event){(uint8_t)id, positional, x, y, gain};
  CAP.head = next;
}

float hf_snd_render_for_test(float *stereo_out, int frames) {
  if (!stereo_out || frames <= 0) return 0.0f;
  const int n = frames < 4096 ? frames : 4096;
  mix_block(stereo_out, n);
  return S.peak;
}

// Where the recordings live.
//
// Tried in order, because the binary runs from three places: the build tree,
// the install prefix, and whatever directory someone happened to be standing
// in. The environment override exists so the assets can be moved without
// relinking.
#define HF_ASSET_PATH_MAX 4096

// Where the recordings live, checked rather than assumed.
//
// This used to try `<exe>/assets/snd`, then `<exe>/../assets/snd`, and return
// the second one whether or not anything was there. Under the check harness the
// executable is `godot/ext/hf_bridge_check`, so both candidates miss the
// repository's `assets/snd` by one directory — and because the search reported
// success anyway, the bank came up with zero recordings and every sound in the
// game was synthesised. Seven CC0 files sat in the tree, are listed in the
// README and in ATTRIBUTION, and had never been heard once.
//
// So: a list of places, each probed with a file that has to be in it. A missing
// directory is still not an error — every one of these sounds has a synthesiser
// behind it — but "looked in the wrong place" and "there is nothing to find"
// are different things and only one of them is fine.
static bool dir_has_recordings(const char *dir) {
  char path[HF_ASSET_PATH_MAX + 64];
  snprintf(path, sizeof path, "%s/explosion_big.wav", dir);
  FILE *f = fopen(path, "rb");
  if (!f) return false;
  fclose(f);
  return true;
}

static bool find_asset_dir(char out[HF_ASSET_PATH_MAX]) {
  const char *env = SDL_getenv("HF_SND_DIR");
  if (env && env[0]) {
    snprintf(out, HF_ASSET_PATH_MAX, "%s", env);
    return dir_has_recordings(out);
  }

  // Where the binary lives, per platform. /proc/self/exe is a Linux answer and
  // the only one this ever had, which is why a Windows build did not get past
  // this function: the game's own path is what the sounds are found from.
  char exe[3800]; // leaves room for the suffix inside HF_ASSET_PATH_MAX
  ssize_t got = -1;
#ifdef _WIN32
  if (GetModuleFileNameA(NULL, exe, (DWORD)(sizeof exe - 1)) > 0) {
    got = (ssize_t)strlen(exe);
  }
#else
  got = readlink("/proc/self/exe", exe, sizeof exe - 1);
#endif
  if (got > 0) {
    exe[got] = '\0';
#ifdef _WIN32
    char *slash = strrchr(exe, '\\');
#else
    char *slash = strrchr(exe, '/');
#endif
    if (slash) {
      *slash = '\0';
      // Beside the binary, one level up, and two: the build tree keeps the
      // assets at the top, the standalone binary in it, and the check harness
      // two directories down inside godot/ext.
      static const char *REL[] = {"/assets/snd", "/../assets/snd", "/../../assets/snd"};
      for (int i = 0; i < 3; i++) {
        snprintf(out, HF_ASSET_PATH_MAX, "%s%s", exe, REL[i]);
        if (dir_has_recordings(out)) return true;
      }
    }
  }

  // And relative to where it was started, which is how Godot runs the game.
  static const char *CWD[] = {"assets/snd", "../assets/snd", "../../assets/snd"};
  for (int i = 0; i < 3; i++) {
    snprintf(out, HF_ASSET_PATH_MAX, "%s", CWD[i]);
    if (dir_has_recordings(out)) return true;
  }

  snprintf(out, HF_ASSET_PATH_MAX, "assets/snd");
  return false;
}

static void load_into(hf_snd_id id, const char *dir, const char *const *names, int n, float gain, float jitter) {
  if (id >= HF_SND_COUNT) return;
  hf_sample_set *set = &SAMPLES[id];
  set->gain = gain;
  set->jitter = jitter;

  // Empty the set before filling it, because this runs again on every start of
  // a run — die, return to the carrier, play again — and `n` is not reset by
  // anything else.
  //
  // Without this the second start appends a second copy on top of the first:
  // three explosion variants become six inside an array of four, so the last
  // two writes land past the end of `variants` and into whatever follows in
  // SAMPLES. That is a segfault inside this loop, on the second run of a
  // session, which is precisely the crash that came back from a real one:
  //
  //   #0 load_into   #1 load_recordings   #2 hf_snd_init_offline
  //
  // The old samples are freed rather than merely forgotten, or reloading would
  // leak every recording in the bank each time a run starts.
  for (int i = 0; i < set->n && i < HF_SAMPLE_VARIANTS; i++) hf_wav_free(&set->variants[i].wav);
  set->n = 0;

  for (int i = 0; i < n && i < HF_SAMPLE_VARIANTS; i++) {
    char path[4352];
    snprintf(path, sizeof path, "%s/%s", dir, names[i]);
    if (hf_wav_load(path, &set->variants[set->n].wav)) {
      set->variants[set->n].loaded = true;
      set->n++;
    }
  }
}

// Loads the recorded sounds, if they are there.
//
// A missing asset is not an error: every one of these has a synthesised
// fallback, so a binary with no assets beside it still makes noise. That is
// also what lets the self-test run in a bare directory.
static int load_recordings(void) {
  char dir[HF_ASSET_PATH_MAX];
  const bool found = find_asset_dir(dir);

  static const char *EXPL_SMALL[3] = {"explosion_small_a.wav", "explosion_small_b.wav", "explosion_small_c.wav"};
  static const char *EXPL_BIG[1] = {"explosion_big.wav"};
  static const char *IMPACT[1] = {"impact_metal.wav"};
  static const char *FLESH[1] = {"impact_flesh.wav"};
  static const char *SHIELD[1] = {"shield_hit.wav"};

  // The two explosion gains are set from a measurement rather than by ear, and
  // the measurement said the old pair was backwards.
  //
  // Every file in the bank is peak-normalised to about -2 dBFS, so the peak
  // says nothing about how loud a sound is; loudness over the attack is what
  // the ear uses, and `tools/look-at-sound.sh` reports both. Measured over the
  // first 250 ms, which is the part of an explosion anyone hears:
  //
  //     explosion_big      -13.5 dB RMS   (gain was 0.95)
  //     explosion_small_a  -12.1
  //     explosion_small_b  -11.8
  //     explosion_small_c  -14.2          (gain was 0.85)
  //
  // The big explosion was *quieter than two of the three small ones*. Its crest
  // factor is higher — a long tail of rumble drags the whole-file RMS down —
  // and a 1.0 dB gain difference could not cover a 1.7 dB deficit, so a capital
  // ship coming apart sounded like a fighter coming apart.
  //
  // Turning the small ones down rather than the big one up, because there is no
  // headroom to turn anything up: everything here is already within 2 dB of full
  // scale and a louder gain clips. These numbers put 4.7 dB between the biggest
  // small explosion and the big one, which is the difference between two events
  // and not two sizes of one.
  load_into(HF_SND_EXPLOSION_SMALL, dir, EXPL_SMALL, 3, 0.45f, 0.07f);
  load_into(HF_SND_EXPLOSION_BIG, dir, EXPL_BIG, 1, 1.05f, 0.04f);
  load_into(HF_SND_IMPACT, dir, IMPACT, 1, 0.70f, 0.10f);
  load_into(HF_SND_IMPACT_FLESH, dir, FLESH, 1, 0.80f, 0.10f);
  load_into(HF_SND_SHIELD_HIT, dir, SHIELD, 1, 0.65f, 0.08f);

  int total = 0;
  for (int i = 0; i < HF_SND_COUNT; i++) total += SAMPLES[i].n;
  // Silence about this is how the recordings stayed unplayed: the bank had
  // none, everything fell back to the synthesiser, and the game sounded
  // finished. One line, once, when the files are not where they should be.
  if (!found || total == 0) {
    fprintf(stderr, "hulkfall: no recordings found (looked from '%s'); every sound will be synthesised\n", dir);
  }
  return total;
}

// How many recordings were loaded, and how many sounds are still synthesised.
void hf_snd_report(int *recorded, int *synth_only);

void hf_snd_report(int *recorded, int *synth_only) {
  int rec = 0, syn = 0;
  for (int i = 0; i < HF_SND_COUNT; i++) {
    if (SAMPLES[i].n > 0) rec++;
    else syn++;
  }
  if (recorded) *recorded = rec;
  if (synth_only) *synth_only = syn;
}

// What each sound is called, and what makes it in the game.
//
// The enum identifiers were the only names these had, which was fine while the
// only reader was the mixer. It stopped being fine the moment anyone wanted to
// listen to them one at a time: a screen listing "sound 7" tells the player
// nothing, and an agent asked to improve the bank cannot say which sounds it
// changed. The pair is the name and the event, because both are needed — the
// name to refer to it, the event to know what it is for.
typedef struct {
  const char *name;
  const char *event;
} hf_snd_blurb;

static const hf_snd_blurb HF_SND_BLURBS[HF_SND_COUNT] = {
    [HF_SND_SHOT_AUTOCANNON] = {"SHOT AUTOCANNON", "the default gun, every shot"},
    [HF_SND_SHOT_RAILGUN] = {"SHOT RAILGUN", "a slug leaving a long barrel"},
    [HF_SND_SHOT_MORTAR] = {"SHOT MORTAR", "a heavy round, lobbed"},
    [HF_SND_SHOT_MISSILE] = {"SHOT MISSILE", "a launch, not a shot"},
    [HF_SND_SHOT_PD] = {"SHOT POINT DEFENCE", "the fast, small gun"},
    [HF_SND_SHOT_BEAM] = {"SHOT BEAM", "a beam starting up"},
    [HF_SND_SHOT_FLAK] = {"SHOT FLAK", "a flak burst"},
    [HF_SND_SHOT_PLASMA] = {"SHOT PLASMA", "a plasma bolt"},
    [HF_SND_SHOT_ION] = {"SHOT ION", "an ion bolt"},
    [HF_SND_SHOT_ARC] = {"SHOT ARC", "an arc, crackling"},
    [HF_SND_SHOT_MINE] = {"SHOT MINE", "a mine laid, not fired"},
    [HF_SND_SHOT_DRONE] = {"SHOT DRONE", "an escort's gun"},
    [HF_SND_IMPACT] = {"IMPACT METAL", "a round landing on a hull"},
    [HF_SND_IMPACT_FLESH] = {"IMPACT FLESH", "the same, on something alive"},
    [HF_SND_SHIELD_HIT] = {"SHIELD HIT", "a round stopped by the bubble"},
    [HF_SND_EXPLOSION_SMALL] = {"EXPLOSION SMALL", "a module going up"},
    [HF_SND_EXPLOSION_BIG] = {"EXPLOSION BIG", "a hull going up"},
    [HF_SND_SECTION_TORN] = {"SECTION TORN", "a large piece coming away"},
    [HF_SND_PICKUP] = {"PICKUP", "salvage collected"},
    [HF_SND_LEVEL_UP] = {"LEVEL UP", "the card screen opening"},
    [HF_SND_UI_CLICK] = {"UI CLICK", "a menu answered"},
    [HF_SND_BOSS_ARRIVE] = {"BOSS ARRIVE", "something large arriving"},
};

const char *hf_snd_name(hf_snd_id id) {
  if (id < 0 || id >= HF_SND_COUNT) return "?";
  return HF_SND_BLURBS[id].name ? HF_SND_BLURBS[id].name : "?";
}

const char *hf_snd_cause(hf_snd_id id) {
  if (id < 0 || id >= HF_SND_COUNT) return "?";
  return HF_SND_BLURBS[id].event ? HF_SND_BLURBS[id].event : "?";
}

bool hf_snd_has_fallback(hf_snd_id id) {
  if (id < 0 || id >= HF_SND_COUNT) return false;
  // A definition with no duration is an empty table row.
  return HF_SND_DEFS[id].dur > 0.0f;
}

void hf_snd_probe_assets(int *files, long *frames, int *silent) {
  int any = 0;
  for (int i = 0; i < HF_SND_COUNT; i++) any += SAMPLES[i].n;
  if (any == 0) load_recordings();

  int f = 0, sil = 0;
  long total = 0;
  for (int i = 0; i < HF_SND_COUNT; i++) {
    for (int k = 0; k < SAMPLES[i].n; k++) {
      const hf_wav *w = &SAMPLES[i].variants[k].wav;
      f++;
      total += w->frames;
      // Peak of the whole file. A file that decoded to nothing is worse than a
      // missing one: it looks present and plays silence.
      int peak = 0;
      for (int s = 0; s < w->frames; s++) {
        const int v = w->pcm[s] < 0 ? -w->pcm[s] : w->pcm[s];
        if (v > peak) peak = v;
      }
      if (peak < 64) sil++;
    }
  }
  if (files) *files = f;
  if (frames) *frames = total;
  if (silent) *silent = sil;
}

bool hf_snd_init(bool enabled) {
  memset(&S, 0, sizeof S);
  S.master = 0.55f;
  S.rng = 0x5eed1234u;
  S.enabled = enabled;

  // The recordings are loaded even when the mixer is off, so that a headless
  // run can report what it would have played. Loading is the part worth
  // testing; whether a device exists is the machine's business.
  const int recorded = load_recordings();

  if (!enabled) return true;

  if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
    fprintf(stderr, "hulkfall: audio unavailable (%s); carrying on in silence\n", SDL_GetError());
    S.enabled = false;
    return true;
  }

  SDL_AudioSpec spec;
  SDL_zero(spec);
  spec.format = SDL_AUDIO_F32;
  spec.channels = 2;
  spec.freq = HF_SND_RATE;

  S.stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, audio_callback, NULL);
  if (!S.stream) {
    fprintf(stderr, "hulkfall: no audio device (%s); carrying on in silence\n", SDL_GetError());
    S.enabled = false;
    return true;
  }
  SDL_ResumeAudioStreamDevice(S.stream);
  S.ready = true;
  {
    int rec = 0, syn = 0;
    hf_snd_report(&rec, &syn);
    fprintf(stderr, "hulkfall: audio %d Hz, %d voices, %d recorded sounds (%d files), %d synthesised\n",
            HF_SND_RATE, HF_SND_VOICES, rec, recorded, syn);
  }
  return true;
}

// Starts the mixer without opening a device.
//
// A host that owns audio wants the events, not the samples, and opening an
// audio device inside someone else's process is rude and occasionally fatal.
// Everything below hf_snd_play works exactly as it does with a device; only
// the callback that would have drained the voices is missing, and the host
// pulls them instead.
bool hf_snd_init_offline(void) {
  hf_snd_init(false);
  S.enabled = true;
  S.ready = false; // no device, so nothing is being played by us
  return true;
}

void hf_snd_shutdown(void) {
  if (S.stream) {
    SDL_DestroyAudioStream(S.stream);
    S.stream = NULL;
  }
  if (S.enabled) SDL_QuitSubSystem(SDL_INIT_AUDIO);
  S.ready = false;
  S.enabled = false;
}

bool hf_snd_ready(void) { return S.ready; }

// Voices started on a recording rather than the synthesiser. Zero means the
// files are in the bank and in nobody's ears.
uint64_t hf_snd_recordings_played(void) { return S.recordings; }

// How many recorded files the bank actually holds. Zero means the assets were
// not found from this working directory, which is a different failure from
// "found and never played" and has to be told apart from it.
int hf_snd_recording_count(void) {
  int total = 0;
  for (int i = 0; i < HF_SND_COUNT; i++) total += SAMPLES[i].n;
  return total;
}

void hf_snd_set_master(float gain) { S.master = gain < 0.0f ? 0.0f : (gain > 1.0f ? 1.0f : gain); }

// Claims a voice. The oldest playing one is stolen, so a busy fight loses its
// oldest sound rather than its newest.
static hf_voice *claim_voice(void) {
  for (int i = 0; i < HF_SND_VOICES; i++) {
    if (!S.voices[i].active) return &S.voices[i];
  }
  hf_voice *oldest = &S.voices[0];
  for (int i = 1; i < HF_SND_VOICES; i++) {
    if (S.voices[i].t > oldest->t) oldest = &S.voices[i];
  }
  return oldest;
}

// Starts a recording on this voice, if the bank has one for the sound.
//
// The seven CC0 files have been loaded, counted and reported since they were
// added, and not one of them has ever been heard: `hf_snd_play` set `v->def` and
// never set `v->sample`, so every sound in the game — including the three
// explosion variants and the two impacts the files exist for — came out of the
// synthesiser. The mixer has had the whole playback path the entire time
// (interpolated, detuned, panned); what was missing was one assignment.
//
// Returns false when there is nothing recorded for this id, which is the signal
// to synthesise it instead. A missing asset is not an error: a binary with no
// assets beside it still makes every sound in the game.
static bool start_recording(hf_voice *v, hf_snd_id id) {
  hf_sample_set *set = &SAMPLES[id];
  if (set->n <= 0) return false;

  // One of the variants, and a small detune on top. Variants matter more than
  // they look: a fight fires the same explosion a hundred times, and a hundred
  // identical plays is the fastest way to make a game sound cheap.
  S.rng ^= S.rng << 13;
  S.rng ^= S.rng >> 17;
  S.rng ^= S.rng << 5;
  const int pick = (int)(S.rng % (uint32_t)set->n);
  const hf_sample *sm = &set->variants[pick];
  if (!sm->loaded || !sm->wav.pcm || sm->wav.frames <= 1) return false;

  v->sample = sm;
  v->pos = 0.0;
  // Source rate over output rate, with the detune: a recording played at its
  // own rate is the same sound every time, which is the thing the variants are
  // there to avoid.
  const float jitter = set->jitter > 0.0f ? set->jitter : 0.0f;
  const float detune = 1.0f + ((float)(S.rng % 2001u) / 1000.0f - 1.0f) * jitter;
  const float rate = sm->wav.rate > 0 ? (float)sm->wav.rate : (float)HF_SND_RATE;
  v->step = (rate / (float)HF_SND_RATE) * detune;
  v->gain = set->gain;
  S.recordings++;
  return true;
}

void hf_snd_play(hf_snd_id id) {
  if (id < 0 || id >= HF_SND_COUNT) return;
  capture_push(id, false, 0.0f, 0.0f, 1.0f);
  hf_voice *v = claim_voice();
  memset(v, 0, sizeof *v);
  v->active = true;
  v->gain = HF_SND_DEFS[id].gain;
  v->pan = 0.0f;
  // Seeded per voice from the mixer's own stream, so two shots in a row are
  // never the identical waveform.
  S.rng ^= S.rng << 13;
  S.rng ^= S.rng >> 17;
  S.rng ^= S.rng << 5;
  v->rng = S.rng | 1u;
  // A recording if there is one, the synthesiser if there is not.
  if (!start_recording(v, id)) v->def = &HF_SND_DEFS[id];
}

void hf_snd_play_at(hf_snd_id id, float x, float y, float lx, float ly) {
  if (id < 0 || id >= HF_SND_COUNT) return;

  const float dx = x - lx, dy = y - ly;
  const float d2 = dx * dx + dy * dy;

  // Beyond earshot, drop it. The pool is small and the far side of an arena
  // full of wrecks is not worth a voice.
  const float earshot = 1500.0f;
  if (d2 > earshot * earshot) return;

  const float d = sqrtf(d2);
  float atten = 1.0f - d / earshot;
  atten *= atten;
  capture_push(id, true, x, y, atten);

  hf_voice *v = claim_voice();
  memset(v, 0, sizeof *v);
  v->active = true;
  v->gain = HF_SND_DEFS[id].gain * atten;

  // Panning from the horizontal offset only: the camera looks straight down,
  // so there is no meaningful front or back to place a sound in.
  v->pan = dx / (fabsf(dx) + 300.0f);

  S.rng ^= S.rng << 13;
  S.rng ^= S.rng >> 17;
  S.rng ^= S.rng << 5;
  v->rng = S.rng | 1u;
  // A recording plays at the loudness it was measured at, and a positional one
  // is then attenuated like anything else: the set's gain is a balance between
  // the files, not a licence to ignore distance.
  if (start_recording(v, id)) {
    v->gain *= atten;
  } else {
    v->def = &HF_SND_DEFS[id];
  }
}
