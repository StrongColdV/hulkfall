// snd.h — procedural sound.
//
// There are no audio files in this project, for the same reason there are no
// image files: everything is generated. A weapon sound is a description — a
// waveform, a pitch sweep, an envelope, a little noise — and the mixer turns
// that description into samples on demand. It keeps the build to one binary
// and it means a new weapon gets a voice by writing one table row.
//
// The mixer is a fixed pool of voices. When they run out the oldest is stolen,
// which is the right failure: in a fight the newest explosion is the one the
// player is looking at.
#ifndef HF_SND_H
#define HF_SND_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
  HF_SND_SHOT_AUTOCANNON = 0,
  HF_SND_SHOT_RAILGUN,
  HF_SND_SHOT_MORTAR,
  HF_SND_SHOT_MISSILE,
  HF_SND_SHOT_PD,
  HF_SND_SHOT_BEAM,
  HF_SND_SHOT_FLAK,
  HF_SND_SHOT_PLASMA,
  HF_SND_SHOT_ION,
  HF_SND_SHOT_ARC,
  HF_SND_SHOT_MINE,
  HF_SND_SHOT_DRONE,
  HF_SND_IMPACT,
  HF_SND_IMPACT_FLESH, // the same event on a living hull, which is a different noise
  HF_SND_SHIELD_HIT,
  HF_SND_EXPLOSION_SMALL,
  HF_SND_EXPLOSION_BIG,
  HF_SND_SECTION_TORN, // a large piece of hull coming away
  HF_SND_PICKUP,
  HF_SND_LEVEL_UP,
  HF_SND_UI_CLICK,
  HF_SND_BOSS_ARRIVE,
  HF_SND_COUNT
} hf_snd_id;

// Starts the mixer. `enabled` false leaves every call below a no-op, which is
// what a headless run wants: opening an audio device on a machine with no
// sound server is a slow way to fail.
bool hf_snd_init(bool enabled);
void hf_snd_shutdown(void);
bool hf_snd_ready(void);

// Voices started on a recorded file rather than the synthesiser.
uint64_t hf_snd_recordings_played(void);
int hf_snd_recording_count(void);

// Plays a sound at a world position. `lx, ly` is the listener — the player —
// and is used for distance attenuation and a crude stereo position, which is
// most of what makes a fight feel like it is happening around you rather than
// in front of you.
void hf_snd_play_at(hf_snd_id id, float x, float y, float lx, float ly);

// Plays a sound with no position: interface, level-ups, the player's own guns.
void hf_snd_play(hf_snd_id id);

void hf_snd_set_master(float gain); // 0..1

// How many sounds are backed by a recording, and how many are still made by
// the synthesiser. Reported at startup and asserted by the self-test: "the
// recordings loaded" is the one thing about audio that can be checked without
// hearing it.
void hf_snd_report(int *recorded, int *synth_only);

// Loads the recordings if they have not been loaded yet, and reports:
// how many files, how many frames in total, and whether any of them is silent.
// The self-test uses this because "the assets are there and are not silence"
// is the only claim about audio that can be checked without hearing it.
void hf_snd_probe_assets(int *files, long *frames, int *silent);

// Whether a sound has a synthesiser definition behind it, so that a machine
// with no assets still hears something for every event.
bool hf_snd_has_fallback(hf_snd_id id);

// What a sound is called and what causes it, for anything that has to show one
// to a person rather than play it in a fight.
const char *hf_snd_name(hf_snd_id id);
const char *hf_snd_cause(hf_snd_id id);

// Renders samples without an audio device and returns the peak of the block.
//
// The mixer is the one part of this project whose output nobody can look at,
// and "it initialised without an error" is not evidence that it produces
// anything. This is how the self-test hears it: play a sound, render a block,
// and insist the block is not silence.
// ── handing the sound to a host ──────────────────────────────────────────────
//
// A window has its own audio engine, so the mixer is used for its *design*
// rather than its output: the host renders each sound once and then plays it
// when one of these events arrives.

// The mixer's sample rate. Public because a host has to build its own streams
// at the same rate, and because the buffer sizes below are expressed in frames
// of it.
#define HF_SND_RATE 48000

#define HF_SND_CAPTURE_MAX 128

typedef struct {
  uint8_t id;
  bool positional; // false for the interface and the player's own guns
  float x, y;      // world position, meaningless when not positional
  float gain;      // the attenuation the mixer already worked out
} hf_snd_event;

// The mixer runs, but no device is opened. For a host that owns audio.
bool hf_snd_init_offline(void);

// Records events instead of only mixing them. Turning it on clears anything
// already queued, so a host that starts listening does not receive a burst of
// everything that happened before it asked.
void hf_snd_capture(bool on);
int hf_snd_capture_take(hf_snd_event *out, int cap);

float hf_snd_render_for_test(float *stereo_out, int frames);

#endif // HF_SND_H
