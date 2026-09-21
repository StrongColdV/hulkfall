// png.h — a minimal PNG writer built on zlib.
//
// We link SDL3 but not SDL3_image (it is not installed here), and the
// verification loop needs real PNGs: `--shot` writes one, and those files are
// the only way anyone — human or tool — sees what the renderer actually did.
// PNG is a short enough format to write directly: an 8-byte signature, three
// chunks, and a zlib stream that zlib itself produces.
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

#endif // HF_PNG_H
