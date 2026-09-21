// png.c — see png.h.
#include "png.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

// ── chunk plumbing ───────────────────────────────────────────────────────────

static void put_u32be(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24);
  p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8);
  p[3] = (uint8_t)v;
}

// A PNG chunk is length + type + payload + CRC32 over (type + payload).
// Writing it in one helper keeps the three call sites honest.
static bool write_chunk(FILE *f, const char type[4], const uint8_t *data, size_t len) {
  uint8_t head[8];
  put_u32be(head, (uint32_t)len);
  memcpy(head + 4, type, 4);
  if (fwrite(head, 1, 8, f) != 8) return false;
  if (len && fwrite(data, 1, len, f) != len) return false;

  uLong crc = crc32(0L, Z_NULL, 0);
  crc = crc32(crc, (const Bytef *)type, 4);
  if (len) crc = crc32(crc, (const Bytef *)data, (uInt)len);

  uint8_t tail[4];
  put_u32be(tail, (uint32_t)crc);
  return fwrite(tail, 1, 4, f) == 4;
}

// ── public ───────────────────────────────────────────────────────────────────

bool hf_png_save(const char *path, SDL_Surface *surf) {
  if (!path || !surf) return false;

  // Normalise to a known layout. SDL_RenderReadPixels hands back XRGB8888 on
  // this renderer, but converting explicitly means the byte order below is a
  // documented fact rather than an assumption about the driver.
  SDL_Surface *rgb = SDL_ConvertSurface(surf, SDL_PIXELFORMAT_XRGB8888);
  if (!rgb) {
    fprintf(stderr, "hulkfall: png: convert failed: %s\n", SDL_GetError());
    return false;
  }

  const int w = rgb->w, h = rgb->h;
  const size_t stride = (size_t)w * 3;
  // Each scanline is prefixed with a filter byte; filter 0 (None) keeps the
  // encoder trivial and compresses fine on flat-shaded art.
  const size_t raw_len = (stride + 1) * (size_t)h;
  uint8_t *raw = malloc(raw_len);
  if (!raw) {
    SDL_DestroySurface(rgb);
    return false;
  }

  const uint8_t *src = (const uint8_t *)rgb->pixels;
  for (int y = 0; y < h; y++) {
    uint8_t *dst = raw + (stride + 1) * (size_t)y;
    *dst++ = 0; // filter: None
    const uint8_t *row = src + (size_t)y * (size_t)rgb->pitch;
    for (int x = 0; x < w; x++) {
      // XRGB8888 in memory on a little-endian machine is B,G,R,X.
      dst[0] = row[2];
      dst[1] = row[1];
      dst[2] = row[0];
      dst += 3;
      row += 4;
    }
  }

  uLongf comp_len = compressBound((uLong)raw_len);
  uint8_t *comp = malloc(comp_len);
  if (!comp) {
    free(raw);
    SDL_DestroySurface(rgb);
    return false;
  }
  // compress() emits a zlib stream, which is exactly what an IDAT payload is.
  if (compress2(comp, &comp_len, raw, (uLong)raw_len, 6) != Z_OK) {
    fprintf(stderr, "hulkfall: png: deflate failed\n");
    free(comp);
    free(raw);
    SDL_DestroySurface(rgb);
    return false;
  }

  FILE *f = fopen(path, "wb");
  if (!f) {
    fprintf(stderr, "hulkfall: png: cannot open '%s'\n", path);
    free(comp);
    free(raw);
    SDL_DestroySurface(rgb);
    return false;
  }

  static const uint8_t SIG[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
  bool ok = fwrite(SIG, 1, 8, f) == 8;

  if (ok) {
    uint8_t ihdr[13];
    put_u32be(ihdr + 0, (uint32_t)w);
    put_u32be(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8;  // bit depth
    ihdr[9] = 2;  // colour type: truecolour RGB
    ihdr[10] = 0; // deflate
    ihdr[11] = 0; // adaptive filtering
    ihdr[12] = 0; // no interlace
    ok = write_chunk(f, "IHDR", ihdr, sizeof ihdr);
  }
  if (ok) ok = write_chunk(f, "IDAT", comp, (size_t)comp_len);
  if (ok) ok = write_chunk(f, "IEND", NULL, 0);

  if (fclose(f) != 0) ok = false;
  free(comp);
  free(raw);
  SDL_DestroySurface(rgb);

  // Never leave a half-written file claiming to be an image.
  if (!ok) {
    fprintf(stderr, "hulkfall: png: write failed for '%s'\n", path);
    remove(path);
  }
  return ok;
}

// The same writer with the alpha channel kept. Written as a separate function
// rather than a flag on the one above because the two differ in the raw
// scanline layout, and threading a bool through every line to switch three
// constants is how a reader ends up having to hold both cases in their head at
// once for no reason.
bool hf_png_save_rgba(const char *path, SDL_Surface *surf) {
  if (!path || !surf) return false;

  SDL_Surface *rgba = SDL_ConvertSurface(surf, SDL_PIXELFORMAT_ABGR8888);
  if (!rgba) {
    fprintf(stderr, "hulkfall: png: convert failed: %s\n", SDL_GetError());
    return false;
  }

  const int w = rgba->w, h = rgba->h;
  const size_t stride = (size_t)w * 4;
  const size_t raw_len = (stride + 1) * (size_t)h;
  uint8_t *raw = malloc(raw_len);
  if (!raw) {
    SDL_DestroySurface(rgba);
    return false;
  }

  const uint8_t *src = (const uint8_t *)rgba->pixels;
  for (int y = 0; y < h; y++) {
    uint8_t *dst = raw + (stride + 1) * (size_t)y;
    *dst++ = 0; // filter: None
    const uint8_t *row = src + (size_t)y * (size_t)rgba->pitch;
    for (int x = 0; x < w; x++) {
      // ABGR8888 in memory on a little-endian machine is R,G,B,A — already the
      // byte order PNG wants, so this is a straight copy.
      dst[0] = row[0];
      dst[1] = row[1];
      dst[2] = row[2];
      dst[3] = row[3];
      dst += 4;
      row += 4;
    }
  }

  uLongf comp_len = compressBound((uLong)raw_len);
  uint8_t *comp = malloc(comp_len);
  if (!comp) {
    free(raw);
    SDL_DestroySurface(rgba);
    return false;
  }
  if (compress2(comp, &comp_len, raw, (uLong)raw_len, 6) != Z_OK) {
    fprintf(stderr, "hulkfall: png: deflate failed\n");
    free(comp);
    free(raw);
    SDL_DestroySurface(rgba);
    return false;
  }

  FILE *f = fopen(path, "wb");
  if (!f) {
    fprintf(stderr, "hulkfall: png: cannot open '%s'\n", path);
    free(comp);
    free(raw);
    SDL_DestroySurface(rgba);
    return false;
  }

  static const uint8_t SIG[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
  bool ok = fwrite(SIG, 1, 8, f) == 8;

  if (ok) {
    uint8_t ihdr[13];
    put_u32be(ihdr + 0, (uint32_t)w);
    put_u32be(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8;  // bit depth
    ihdr[9] = 6;  // colour type: truecolour with alpha
    ihdr[10] = 0; // deflate
    ihdr[11] = 0; // adaptive filtering
    ihdr[12] = 0; // no interlace
    ok = write_chunk(f, "IHDR", ihdr, sizeof ihdr);
  }
  if (ok) ok = write_chunk(f, "IDAT", comp, (size_t)comp_len);
  if (ok) ok = write_chunk(f, "IEND", NULL, 0);

  if (fclose(f) != 0) ok = false;
  free(comp);
  free(raw);
  SDL_DestroySurface(rgba);

  if (!ok) {
    fprintf(stderr, "hulkfall: png: write failed for '%s'\n", path);
    remove(path);
  }
  return ok;
}
