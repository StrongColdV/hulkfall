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

// ── reading ──────────────────────────────────────────────────────────────────
//
// The writer above is three chunks and a zlib stream. The reader is the same
// format walked in the other direction, and the only part of it that is real
// work is the five filters: a PNG's scanlines are stored as the difference from
// their own left neighbour or the row above, and every pixel is a function of
// pixels already decoded. It cannot be vectorised or skipped, and getting one
// of the five wrong produces an image that is *nearly* right — which is worse
// than one that fails, because it looks like the art is bad.

static uint32_t read_u32be(const uint8_t *p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

// The filter predictor from the spec. Named rather than inlined because it is
// used for one of the five filters and is the one everybody gets wrong.
static int paeth(int a, int b, int c) {
  const int p = a + b - c;
  const int pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
  if (pa <= pb && pa <= pc) return a;
  return pb <= pc ? b : c;
}

// One scanline, in place. `bpp` is bytes per pixel, not channels: a filter
// reaches back one *pixel*, and on a 16-bit file that is not one channel.
static void unfilter(uint8_t *row, const uint8_t *prev, int stride, int bpp, int type) {
  for (int i = 0; i < stride; i++) {
    const int a = i >= bpp ? row[i - bpp] : 0;
    const int b = prev ? prev[i] : 0;
    const int c = (prev && i >= bpp) ? prev[i - bpp] : 0;
    switch (type) {
      case 1: row[i] = (uint8_t)(row[i] + a); break;
      case 2: row[i] = (uint8_t)(row[i] + b); break;
      case 3: row[i] = (uint8_t)(row[i] + ((a + b) >> 1)); break;
      case 4: row[i] = (uint8_t)(row[i] + paeth(a, b, c)); break;
      default: return; // 0 is "no filter", anything else is not a PNG filter
    }
  }
}

bool hf_png_load(const char *path, SDL_Surface **out) {
  if (!path || !out) return false;
  *out = NULL;

  FILE *f = fopen(path, "rb");
  if (!f) return false;
  fseek(f, 0, SEEK_END);
  const long size = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (size < 8) {
    fclose(f);
    return false;
  }
  uint8_t *file = malloc((size_t)size);
  if (!file) {
    fclose(f);
    return false;
  }
  const bool read_ok = fread(file, 1, (size_t)size, f) == (size_t)size;
  fclose(f);
  if (!read_ok) {
    free(file);
    return false;
  }

  static const uint8_t SIG[8] = {137, 80, 78, 71, 13, 10, 26, 10};
  if (memcmp(file, SIG, 8) != 0) {
    free(file);
    return false;
  }

  uint32_t w = 0, h = 0;
  int depth = 0, colour = 0, interlace = 0;
  uint8_t *idat = NULL;
  size_t idat_len = 0;
  uint8_t palette[256][3];
  uint8_t alpha[256];
  int n_palette = 0;
  memset(alpha, 255, sizeof alpha);

  size_t pos = 8;
  bool saw_header = false;
  while (pos + 12 <= (size_t)size) {
    const uint32_t len = read_u32be(file + pos);
    const char *type = (const char *)(file + pos + 4);
    const uint8_t *body = file + pos + 8;
    if (pos + 12 + len > (size_t)size) break; // truncated chunk

    if (memcmp(type, "IHDR", 4) == 0 && len >= 13) {
      w = read_u32be(body);
      h = read_u32be(body + 4);
      depth = body[8];
      colour = body[9];
      interlace = body[12];
      saw_header = true;
    } else if (memcmp(type, "PLTE", 4) == 0) {
      n_palette = (int)(len / 3);
      if (n_palette > 256) n_palette = 256;
      for (int i = 0; i < n_palette; i++) memcpy(palette[i], body + i * 3, 3);
    } else if (memcmp(type, "tRNS", 4) == 0) {
      // Only meaningful for a palette, where it is a per-entry alpha list.
      for (uint32_t i = 0; i < len && i < 256; i++) alpha[i] = body[i];
    } else if (memcmp(type, "IDAT", 4) == 0) {
      uint8_t *grown = realloc(idat, idat_len + len);
      if (!grown) {
        free(idat);
        free(file);
        return false;
      }
      idat = grown;
      memcpy(idat + idat_len, body, len);
      idat_len += len;
    } else if (memcmp(type, "IEND", 4) == 0) {
      break;
    }
    pos += 12 + len;
  }
  free(file);

  // Interlaced is refused rather than half-decoded: Adam7 reorders the
  // scanlines and is a second decoder, and nothing in this project writes one.
  if (!saw_header || !idat || w == 0 || h == 0 || depth != 8 || interlace != 0) {
    free(idat);
    return false;
  }
  int channels;
  switch (colour) {
    case 0: channels = 1; break; // grey
    case 2: channels = 3; break; // RGB
    case 3: channels = 1; break; // palette index
    case 6: channels = 4; break; // RGBA
    default:
      free(idat);
      return false;
  }

  const size_t stride = (size_t)w * (size_t)channels;
  const size_t raw_len = (stride + 1) * (size_t)h;
  uint8_t *raw = malloc(raw_len);
  if (!raw) {
    free(idat);
    return false;
  }
  uLongf got = (uLongf)raw_len;
  if (uncompress(raw, &got, idat, (uLong)idat_len) != Z_OK || got < raw_len) {
    free(raw);
    free(idat);
    return false;
  }
  free(idat);

  SDL_Surface *surf = SDL_CreateSurface((int)w, (int)h, SDL_PIXELFORMAT_RGBA32);
  if (!surf) {
    free(raw);
    return false;
  }

  uint8_t *prev = NULL;
  for (uint32_t y = 0; y < h; y++) {
    uint8_t *row = raw + (stride + 1) * (size_t)y;
    const int type = row[0];
    row++;
    if (type > 4) { // not a filter this format defines
      free(raw);
      SDL_DestroySurface(surf);
      return false;
    }
    unfilter(row, prev, (int)stride, channels, type);
    prev = row;

    uint8_t *dst = (uint8_t *)surf->pixels + (size_t)y * (size_t)surf->pitch;
    for (uint32_t x = 0; x < w; x++) {
      uint8_t r, g, b, a;
      switch (colour) {
        case 0: r = g = b = row[x]; a = 255; break;
        case 2: r = row[x * 3]; g = row[x * 3 + 1]; b = row[x * 3 + 2]; a = 255; break;
        case 3: {
          const int idx = row[x];
          if (idx >= n_palette) {
            free(raw);
            SDL_DestroySurface(surf);
            return false;
          }
          r = palette[idx][0];
          g = palette[idx][1];
          b = palette[idx][2];
          a = alpha[idx];
          break;
        }
        default: r = row[x * 4]; g = row[x * 4 + 1]; b = row[x * 4 + 2]; a = row[x * 4 + 3]; break;
      }
      // Written as four bytes rather than through a packed uint32 so the byte
      // order cannot depend on the machine this was compiled on.
      dst[x * 4 + 0] = r;
      dst[x * 4 + 1] = g;
      dst[x * 4 + 2] = b;
      dst[x * 4 + 3] = a;
    }
  }
  free(raw);
  *out = surf;
  return true;
}
