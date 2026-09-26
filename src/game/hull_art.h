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
  // Where this hull was loaded from: a mount's `art` names a file beside it.
  char dir[256];
  SDL_Surface *sprite;
  // The section map drawn in the shipyard: one flat colour per kind of module,
  // painted over the artwork by the author. When it is there it *is* the
  // anatomy — the bridge is where the author put it — and the guesses below
  // (nearest the middle is the reactor, three straight rows are a flight deck)
  // are what happens when a hull arrives without one.
  SDL_Surface *sections;
  hf_hull_grid grid;
  // Where the hull sits inside its own sprite, normalized to -0.5..0.5 nose to
  // tail and across. The drawing is exported with whatever margin the author
  // left and a rotated hull has to turn about its middle, not about the corner
  // of the file it happens to be in.
  float cx, cy;
  // Hardpoints, in sprite pixels, both from tools rather than by eye: engines
  // because an engine glows warm and nothing else on a ship does, and guns
  // because a mount stands on a shoulder one cell in from the silhouette edge,
  // paired across the hull. `tools/hull-guns.py` draws its placements back onto
  // the drawing so the rule can be looked at rather than trusted.
  struct { float x, y, r; } engines[8];
  int n_engines;
  // A gun mount, and — when the author declared them — the things that make it a
  // *mount* rather than a point where a barrel happens to be: which side of the
  // hull it is on, where its field of fire is centred and how wide that is, how
  // fast its barrels swing, and whether it has one barrel or two.
  //
  // All of it is optional and all of it defaults to the weapon's own table row,
  // so the twelve pirate hulls that were drawn before any of this existed load
  // exactly as they always did.
  struct {
    float x, y, r;
    int side;          // -1 port, 0 on the centreline, +1 starboard
    float bearing;     // radians off the nose the field of fire is centred on
    float arc;         // half-width of that field; 0 for the weapon's own
    float traverse;    // radians per second; 0 for the weapon's own
    int barrels;       // 1, or 2 for a twin mount that alternates
    float sep;         // sprite pixels between two barrels' centrelines
    // The rectangle of the *artwork* that belongs to this mount and has to turn
    // with it: a barbette and its barrels for a turret, an armoured pocket and a
    // short barrel for a machine-gun nest. Zero width means the mount has none,
    // which is every drawing made before this existed — those keep their guns
    // baked into the hull, where they cannot move.
    int vis_x, vis_y, vis_w, vis_h;
    // And the author's own separation of it, when there is one: a file name in
    // the hull's own directory holding that mount alone on a transparent canvas
    // the size of the hull's. That is the honest form of the same information —
    // the sheet draws the hull with the turret removed, so there is no rectangle
    // to cut and no deck to invent — and it takes precedence over `vis` when it
    // is there. See tools/filia-layers.py.
    char art[48];
  } guns[16];
  int n_guns;
  // Manoeuvring thrusters: outboard, at the ends, where the lever arm is.
  struct { float x, y, r; } rcs[8];
  int n_rcs;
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
// The same, appending to what is already there. Two directories are two
// rosters — the enemies' and the player's — and a hull the player flies must not
// also be an enemy, which is what putting them in one directory would mean.
int hf_hull_art_add(hf_hull_art_set *set, const char *dir);
void hf_hull_art_free(hf_hull_art_set *set);

// The n-th hull of a size class, or -1. The roster has one slot per faction per
// size, so this is how a level made of drawn ships asks for "a pirate fighter"
// without knowing any of their names.
int hf_hull_art_of_class(const hf_hull_art_set *set, int size_class, int nth);

// The entry whose name matches, case-insensitively, or -1.
int hf_hull_art_find(const hf_hull_art_set *set, const char *name);

// The shipyard's palette colour for a module kind, so a map can be written as
// well as read. False for a kind the palette does not carry.
bool hf_hull_kind_colour(uint8_t kind, uint8_t *r, uint8_t *g, uint8_t *b);

// ── the bridge to the destruction model ──────────────────────────────────────
//
// The damage model is already written and already cuts a hull along hf_module:
// it takes plates off one at a time, sheds whatever a load-bearing one was
// holding, and hands each piece to debris with the pixel rectangle it owned so
// the wreckage carries the ship's own artwork. None of that needs rebuilding
// for a drawn hull. What a drawn hull needs is to be expressed in those terms,
// which is this.
#include "game/ship.h"

// Fills `mods` and `grid` from a hull's cell grid. Returns the module count, or
// -1 if either array is too small or the hull has no cells.
//
// `grid` is gw by gh and is indexed regardless of where the drawing sits inside
// its own sprite, so a hull drawn with a margin produces the same structure as
// one drawn tight.
//
// Hit points are `hp_total` split evenly across the modules. That is also a
// split by area, because the cells are square and equal — and the class still
// tells, because hp_total carries it: a fighter's 900 across 29 modules is 31
// a plate and a dreadnought's 48000 across 326 is 147. Dividing by anything
// else would make the class a property of how finely the ship happened to be
// cut, which is a fact about the grid and not about the ship.
//
// The reactor is the module nearest the middle of the hull. A generated hull
// gets its core from its architecture, which a drawing does not have.
int hf_hull_art_modules(const hf_hull_art *a, hf_module *mods, int mod_cap, uint8_t *grid, int gw, int gh,
                        float hp_total);

// Turns a drawn hull into a design the rest of the game already knows how to
// fly, shoot and break. `ren` is needed because a sprite is what the renderers
// draw and a surface is not.
//
// The hull's own surface is wrapped, not copied, so it has to outlive the
// design — which it does, because it belongs to the registry entry. The damage
// model cuts holes into that artwork and hands the pieces to debris, and a copy
// would leave the wreckage carrying pixels nobody updated.
//
// Everything the generated path fills from its silhouette is filled here from
// the grid: the half-widths from the widest covered cell in each row, the cell
// size from the length over the row count, the engines from the slot file, and
// the reactor from the module the conversion marked.
bool hf_hull_art_design(const hf_hull_art *a, SDL_Renderer *ren, hf_ship_design *out, uint64_t seed,
                       hf_faction faction);

#endif // HF_HULL_ART_H
