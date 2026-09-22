// png.h — a minimal PNG reader and writer, built on zlib.
//
// We link SDL3 but not SDL3_image (it is not installed here). The writer came
// first: `--shot` writes a PNG, and those files are the only way anyone — human
// or tool — sees what the renderer actually did. PNG is a short enough format to
// write directly: an 8-byte signature, three chunks, and a zlib stream that zlib
// produces.
//
// The reader came later, when the hulls stopped being generated and started
// being drawn. The simulation owns the hull sprite — the destruction model cuts
// holes into it and hands the pieces to debris — so the pixels have to exist in
// C, and Godot loading the file instead would leave the standalone renderer
// without a ship to draw.
#ifndef HF_PNG_H
#define HF_PNG_H

#include <SDL3/SDL.h>
#include <stdbool.h>

// Writes `surf` as a 24-bit RGB PNG. Any SDL pixel format is accepted; the
// surface is converted internally. Returns false and leaves no file behind on
// failure, so a caller can trust that a `true` return means a readable image.
//
// Alpha is dropped. That is right for a screenshot — the frame has already been
// composited over something — and wrong for a sprite, where the transparent
// margin *is* the silhouette. Use hf_png_save_rgba for those.
bool hf_png_save(const char *path, SDL_Surface *surf);

// Writes `surf` as a 32-bit RGBA PNG. Same contract, but the alpha channel is
// preserved, which is what a baked hull needs: a hull blitted without its alpha
// is a rectangle.
bool hf_png_save_rgba(const char *path, SDL_Surface *surf);

// Reads a PNG into a newly created 32-bit RGBA surface, which the caller owns
// and frees with SDL_DestroySurface.
//
// Handles 8 bits per channel in colour types 0 (grey), 2 (RGB), 3 (palette) and
// 6 (RGBA) — everything an authoring tool emits by default, and everything this
// file's own writer produces. Interlaced files are refused rather than
// half-decoded: one flag and a different scanline order is a whole second
// decoder, and nothing here writes one.
//
// Returns false and sets no surface on any failure, so a caller can trust that
// a true return means a usable image.
bool hf_png_load(const char *path, SDL_Surface **out);

#endif // HF_PNG_H
