// hull_art.h — a hull that was drawn rather than generated.
//
// The generated hulls are symmetric by construction, and everything about them
// follows from one curve: a half-width per row, which gives the silhouette, the
// armour rings and the module grid the destruction model cuts along. A drawn
// hull has none of that. Measuring the tracer against the user's twelve pirate
// ships settled it — 73% to 83% of each drawing fell outside a symmetric curve,
// with 2% to 23% of every ship having no mirror pixel at all.
//
// So a drawing is cut along its own alpha instead: square cells over the
// drawing's bounding box, a cell becomes a module when enough of it is covered,
// and disconnected groups of modules become sections. That measured 94% to 98%
// of the drawing inside a module, and it turns the asymmetry into structure —
// a wing that only sticks out on one side is its own group and can be shot off
// on its own.
//
// The pixel walk lives here rather than in ship.c because ship.c is where the
// generated hulls live, and the whole point of this is that a drawn hull owes
// nothing to how a generated one is built.
#ifndef HF_HULL_ART_H
#define HF_HULL_ART_H

#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct {
  int cols, rows;
  int x0, y0;      // the drawing's bounding box, in sprite pixels
  float cell;      // sprite pixels per cell; square, so one number
  uint8_t *cells;  // cols*rows, 1 where the cell is hull
  int n_modules;
  int n_sections;
  int largest_section;
  int smallest_section;
  // What fraction of the drawing's opaque pixels landed in a module. This is
  // the number that says whether the grid is a description of the ship or a
  // rough sketch of it, and the same measure is used by the silhouette tracer
  // on the generated hulls so the two can be compared at all.
  float coverage;
} hf_hull_grid;

// Cuts `surf` into a grid of `rows` rows, with square cells. `fill` is the
// fraction of a cell that has to be covered for it to be hull — 0.35 matches
// what the Python prototype settled on against these twelve drawings.
//
// Returns false and leaves `out` zeroed when the surface has nothing opaque in
// it, which is a drawing that failed to load rather than a ship with no shape.
bool hf_hull_grid_build(SDL_Surface *surf, int rows, float fill, hf_hull_grid *out);
void hf_hull_grid_free(hf_hull_grid *g);

// The grid as text, one row per line, '#' for a module and '.' for empty. For
// a test to print and for a person to read; a seam through a gun turret is
// obvious in this and invisible in a module count.
void hf_hull_grid_print(const hf_hull_grid *g);

// ── the registry ─────────────────────────────────────────────────────────────
//
// One entry per drawing on disk. A directory of them is the faction: the sheet
// the user drew was twelve ships with a name and a size each, and the game needs
// exactly that and nothing more to put them in the air.
#define HF_HULL_ART_MAX 64
#define HF_HULL_ART_NAME 40

typedef struct {
  char name[HF_HULL_ART_NAME];
  int size_class;  // hf_size_class, kept as int so this header owes ship.h nothing
  float length;    // world units, nose to tail
  SDL_Surface *sprite;
  hf_hull_grid grid;
  // Where the hull sits inside its own sprite, normalized to -0.5..0.5 nose to
  // tail and across. The drawing is exported with whatever margin the author
  // left and a rotated hull has to turn about its middle, not about the corner
  // of the file it happens to be in.
  float cx, cy;
} hf_hull_art;

typedef struct {
  hf_hull_art items[HF_HULL_ART_MAX];
  int n;
} hf_hull_art_set;

// Loads every PNG in `dir` that has a sidecar beside it. Returns how many were
// loaded; a hull whose sprite will not read is skipped and named on stderr,
// because a faction that silently comes up one ship short is a bug that gets
// blamed on the spawner.
int hf_hull_art_load(hf_hull_art_set *set, const char *dir);
void hf_hull_art_free(hf_hull_art_set *set);

// The entry whose name matches, case-insensitively, or -1.
int hf_hull_art_find(const hf_hull_art_set *set, const char *name);

#endif // HF_HULL_ART_H
