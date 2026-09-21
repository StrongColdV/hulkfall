// wav.h — the smallest possible WAV reader.
//
// Only what the sound assets need: uncompressed PCM, 16-bit, any channel
// count, any sample rate. Anything else is rejected rather than guessed at.
//
// This exists because the project links SDL3 and nothing else. SDL3 cannot
// decode Ogg Vorbis, and adding a decoder for seven short sounds would cost
// more than converting the files at authoring time did. WAV is the one format
// that needs no library at all.
#ifndef HF_WAV_H
#define HF_WAV_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
  int16_t *pcm;  // mono, signed 16-bit
  int frames;
  int rate;
} hf_wav;

// Reads a WAV into memory. Returns false and leaves `out` zeroed on anything
// unexpected, so a missing or malformed asset degrades to silence rather than
// to a crash.
bool hf_wav_load(const char *path, hf_wav *out);
void hf_wav_free(hf_wav *w);

#endif // HF_WAV_H
