#include "engine/wav.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8)); }

bool hf_wav_load(const char *path, hf_wav *out) {
  memset(out, 0, sizeof *out);

  FILE *f = fopen(path, "rb");
  if (!f) return false;

  fseek(f, 0, SEEK_END);
  const long size = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (size < 44 || size > (long)(64 * 1024 * 1024)) {
    fclose(f);
    return false;
  }

  uint8_t *buf = malloc((size_t)size);
  if (!buf) {
    fclose(f);
    return false;
  }
  const size_t got = fread(buf, 1, (size_t)size, f);
  fclose(f);
  if (got != (size_t)size) {
    free(buf);
    return false;
  }

  if (memcmp(buf, "RIFF", 4) != 0 || memcmp(buf + 8, "WAVE", 4) != 0) {
    free(buf);
    return false;
  }

  int channels = 0, bits = 0, rate = 0;
  const uint8_t *data = NULL;
  uint32_t data_bytes = 0;

  // Walk the chunks. A WAV is a sequence of them and any of them may be
  // absent, repeated or padded, so guessing at fixed offsets works right up
  // until it does not.
  uint32_t off = 12;
  while (off + 8 <= (uint32_t)size) {
    const uint8_t *id = buf + off;
    const uint32_t len = rd32(buf + off + 4);
    const uint8_t *body = buf + off + 8;
    if (off + 8 + len > (uint32_t)size) break;

    if (memcmp(id, "fmt ", 4) == 0 && len >= 16) {
      const uint16_t fmt = rd16(body);
      channels = rd16(body + 2);
      rate = (int)rd32(body + 4);
      bits = rd16(body + 14);
      // 1 is PCM, 0xFFFE is WAVE_FORMAT_EXTENSIBLE, which is still PCM at the
      // bottom and is what most converters emit for mono.
      if (fmt != 1 && fmt != 0xFFFE) {
        free(buf);
        return false;
      }
    } else if (memcmp(id, "data", 4) == 0) {
      data = body;
      data_bytes = len;
    }

    off += 8 + len + (len & 1); // chunks are word-aligned
  }

  if (!data || channels < 1 || channels > 2 || bits != 16 || rate < 8000 || rate > 192000) {
    free(buf);
    return false;
  }

  const int frames = (int)(data_bytes / (uint32_t)(2 * channels));
  if (frames <= 0) {
    free(buf);
    return false;
  }

  int16_t *pcm = malloc((size_t)frames * sizeof *pcm);
  if (!pcm) {
    free(buf);
    return false;
  }

  // Downmix on the way in, so nothing downstream has to know about channels.
  for (int i = 0; i < frames; i++) {
    if (channels == 1) {
      pcm[i] = (int16_t)rd16(data + (size_t)i * 2);
    } else {
      const int a = (int16_t)rd16(data + (size_t)i * 4);
      const int b = (int16_t)rd16(data + (size_t)i * 4 + 2);
      pcm[i] = (int16_t)((a + b) / 2);
    }
  }

  free(buf);
  out->pcm = pcm;
  out->frames = frames;
  out->rate = rate;
  return true;
}

void hf_wav_free(hf_wav *w) {
  if (!w) return;
  free(w->pcm);
  w->pcm = NULL;
  w->frames = 0;
  w->rate = 0;
}
